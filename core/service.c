#include "desk.h"
#include <libpq-fe.h>
#include <microhttpd.h>
#include <curl/curl.h>
#include <stdatomic.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>

#define BACKLOG 32
#define BODY_LIMIT (4U*1024*1024)
static const char *const engines[ENGINES]={"deterministic","llm"};
#define MANUAL_QUEUE 32
static const char *const manual_actions[]={"buy","sell","close","cancel"};
typedef struct {char id[65];int pair,action;double usd;Time received,quote;} ManualCommand;
typedef struct {ManualCommand command;uint64_t sequence;Time processed;const char *status,*reason;} ManualReceipt;
typedef struct {Desk reference,account[ENGINES],manual;ManualReceipt receipts[MANUAL_QUEUE];uint64_t receipt_sequence;} Snapshot;
typedef struct {
    int64_t revision;
    bool enabled[ENGINES];
    char model[96];
    double input_price,cached_price,output_price;
    int daily_calls;
} Control;
static struct {
    pthread_t writer, reader, researcher;
    Limits limits;
    Study progress[ENGINES][NPAIR],outcome[ENGINES][NPAIR],active[ENGINES][NPAIR];
    Time validation_after;
    char status[ENGINES][NPAIR][96];
    Control control;
    _Atomic bool enabled[ENGINES],credential_failed;
    _Atomic int64_t revision;
    Desk accounts[ENGINES];
    Desk manual,manual_screen;
    ManualCommand manual_requests[MANUAL_QUEUE];
    ManualReceipt manual_receipts[MANUAL_QUEUE];
    _Atomic unsigned manual_in,manual_out;
    uint64_t manual_receipt_sequence,manual_saved;
    _Atomic uint64_t manual_receipt_saved;
    pthread_mutex_t data, screen;
    _Atomic bool failed, stop_read, drain;
    _Atomic unsigned in,out;
    Snapshot pending[BACKLOG];
    Instrument specs[NPAIR];
    Time sampled;
    char *view;
    char *candidates[ENGINES][NPAIR];
    char *assets[3];
    PGconn *db;
    struct MHD_Daemon *http;
    char run[24];
    int64_t id;
    uint64_t saved;
    uint64_t benchmark_saved[ENGINES];
    int64_t llm_calls,input_tokens,cached_tokens,output_tokens,unpriced_calls;
    double estimated_spend;
    int ticks;
} hub={.data=PTHREAD_MUTEX_INITIALIZER,.screen=PTHREAD_MUTEX_INITIALIZER};
static void pause_ms(int ms){
    struct timespec t={0,ms*1000000L};
    nanosleep(&t,NULL);
}
static char *encode(Json *o){
    return strdup(json_object_to_json_string_ext(o,JSON_C_TO_STRING_PLAIN));
}
static char *read_file(const char *file) {
    FILE *f=fopen(file,"rb");
    if(!f) return NULL;
    char *buf=malloc(131073);
    if(!buf){fclose(f);return NULL;}
    size_t n=fread(buf,1,131072,f);
    if(ferror(f)||!feof(f)){free(buf);buf=NULL;}else buf[n]=0;
    fclose(f);
    return buf;
}
static bool command(const char *sql,int n,const char **values){
    PGresult *r=n?PQexecParams(hub.db,sql,n,NULL,values,NULL,NULL,0):PQexec(hub.db,sql);
    bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;
    if(!ok) fprintf(stderr,"Ledger write failed: %.240s\n",PQresultErrorMessage(r));
    PQclear(r);
    return ok;
}
static bool begin_run(void){
    hub.db=PQconnectdb("connect_timeout=5 tcp_user_timeout=6000 keepalives_idle=5 keepalives_interval=2 keepalives_count=2");
    if(PQstatus(hub.db)!=CONNECTION_OK) return false;
    PGresult *lock=PQexec(hub.db,"SELECT pg_try_advisory_lock(327517001)");
    bool owned=PQresultStatus(lock)==PGRES_TUPLES_OK&&!strcmp(PQgetvalue(lock,0,0),"t");
    PQclear(lock);
    if(!owned) return false;
    char *schema=read_file("ledger.sql");
    bool ok=schema&&command("SET statement_timeout=5000",0,NULL)&&command(schema,0,NULL);
    free(schema);
    if(!ok||!command("UPDATE runs SET ended=now(),status='interrupted' WHERE status='running'",0,NULL)) return false;
    PGresult *r=PQexec(hub.db,"INSERT INTO runs DEFAULT VALUES RETURNING id");
    ok=PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r)==1;
    if(ok){
        snprintf(hub.run,sizeof hub.run,"%s",PQgetvalue(r,0,0));
        hub.id=strtoll(hub.run,NULL,10);
    }
    PQclear(r);
    return ok;
}
// Only frames with identical execution assumptions and contract terms may
// share a research batch. Timestamps and account balances are not parameters.
static Json *research_context(const Instrument *c,const Limits *l){
    Json *v=json_object_new_object(),*bands=json_object_new_array();
    puti(v,"version",5);puti(v,"factors",FACTORS);
    putn(v,"tick",c->tick);putn(v,"lot",c->lot);putn(v,"max_units",c->max_units);
    putn(v,"multiplier",c->multiplier);
    putn(v,"deposit",l->deposit);putn(v,"max_trade",l->max_trade);putn(v,"leverage",l->leverage);
    putn(v,"fee_bp",l->fee_bp);putn(v,"slip_bp",l->slip_bp);putn(v,"risk_pct",l->risk_pct);
    putn(v,"halt_pct",l->halt_pct);puti(v,"latency_ms",l->latency_ms);
    for(int k=0;k<c->count;k++){
        Json *b=json_object_new_object();
        putn(b,"usd",c->bands[k].usd);putn(b,"initial",c->bands[k].initial);
        putn(b,"maintenance",c->bands[k].maintenance);json_object_array_add(bands,b);
    }
    json_object_object_add(v,"bands",bands);
    return v;
}
#include "control.inc"
#include "manual.inc"
static bool persist(Snapshot *snapshot){
    Desk *d=&snapshot->reference;
    if(d->seq-hub.saved>AUDIT){fprintf(stderr,"Journal overflow\n");return false;}
    Json *o=summary(d,hub.id);
    putsj(o,"role","reference_baseline");
    json_object_object_add(o,"research_control",control_json());
    Json *benchmarks=json_object_new_array();
    for(int e=0;e<ENGINES;e++){
        Json *item=json_object_new_object(),*account=summary(&snapshot->account[e],hub.id);
        putsj(item,"engine",engines[e]);putb(item,"enabled",atomic_load(&hub.enabled[e]));
        Json *markets=field(account,"markets");
        pthread_mutex_lock(&hub.data);
        for(int i=0;i<NPAIR;i++){
            Json *market=json_object_array_get_idx(markets,i);
            putsj(market,"coordinator_status",hub.status[e][i]);
            Json *decision=field(market,"decision");
            if(!atomic_load(&hub.enabled[e])){
                putb(market,"adaptive",false);putsj(decision,"strategy","disabled");
            }else if(!using_model(&snapshot->account[e].pairs[i],snapshot->account[e].now))
                putsj(decision,"strategy","awaiting_validated_model");
        }
        puti(item,"api_calls",e?hub.llm_calls:0);puti(item,"input_tokens",e?hub.input_tokens:0);
        puti(item,"cached_tokens",e?hub.cached_tokens:0);puti(item,"output_tokens",e?hub.output_tokens:0);
        putn(item,"estimated_api_usd",e?hub.estimated_spend:0);puti(item,"unpriced_calls",e?hub.unpriced_calls:0);
        putn(item,"pnl_after_api_estimate",e&&hub.unpriced_calls?NAN:
            snapshot->account[e].equity-snapshot->account[e].cfg.deposit-(e?hub.estimated_spend:0));
        pthread_mutex_unlock(&hub.data);
        json_object_object_add(item,"account",account);json_object_array_add(benchmarks,item);
    }
    json_object_object_add(o,"benchmarks",benchmarks);
    Json *manual=summary(&snapshot->manual,hub.id);
    putsj(manual,"role","manual_discretionary");
    json_object_object_add(o,"manual",manual);
    Json *events=field(o,"events");
    char *view=encode(o);
    char stamp[32],last[32];
    snprintf(stamp,sizeof stamp,"%lld",(long long)d->now);
    snprintf(last,sizeof last,"%llu",(unsigned long long)hub.saved);
    bool ok=view&&command("BEGIN",0,NULL);
    const char *a[]={hub.run,stamp,view};
    const char *latest[]={hub.run,view};
    if(ok) ok=command("UPDATE runs SET snapshot=$2::jsonb WHERE id=$1",2,latest);
    bool sample=d->now-hub.sampled>=5000||d->seq!=hub.saved;
    if(ok&&sample) ok=command(
        "INSERT INTO observations SELECT $1,$2,($3::jsonb->>'equity')::float8,$3::jsonb-'events' "
        "ON CONFLICT(run,ms) DO UPDATE SET state=excluded.state,equity=excluded.equity",3,a);
    for(int i=0;ok&&i<NPAIR;i++){
        Frame frame;
        if(!capture_frame(d,i,&frame)) continue;
        Json *raw=frame_json(&frame);
        json_object_object_add(raw,"context",research_context(&d->pairs[i].contract,&d->cfg));
        const char *args[]={hub.run,symbols[i],stamp,
            json_object_to_json_string_ext(raw,JSON_C_TO_STRING_PLAIN)};
        ok=command("INSERT INTO research_frames VALUES($1,$2,$3,$4::jsonb) ON CONFLICT DO NOTHING",4,args);
        json_object_put(raw);
    }
    if(ok&&d->seq>hub.saved){
        const char *args[]={hub.run,last,json_object_to_json_string_ext(events,JSON_C_TO_STRING_PLAIN)};
        ok=command("INSERT INTO journal SELECT $1,(v->>'seq')::bigint,(v->>'at')::bigint,v "
                   "FROM jsonb_array_elements($3::jsonb) v WHERE (v->>'seq')::bigint>$2::bigint",3,args);
    }
    for(int e=0;ok&&e<ENGINES;e++){
        const Desk *b=&snapshot->account[e];
        if(b->seq-hub.benchmark_saved[e]>AUDIT){ok=false;break;}
        Json *account=field(json_object_array_get_idx(benchmarks,e),"account");
        const char *args[]={hub.run,engines[e],stamp,json_object_to_json_string_ext(account,JSON_C_TO_STRING_PLAIN)};
        ok=command("INSERT INTO benchmark_accounts VALUES($1,$2,$3,$4::jsonb) ON CONFLICT(run,engine) "
            "DO UPDATE SET ms=excluded.ms,state=excluded.state",4,args);
        char cursor[32];snprintf(cursor,sizeof cursor,"%llu",(unsigned long long)hub.benchmark_saved[e]);
        const char *events_args[]={hub.run,engines[e],cursor,
            json_object_to_json_string_ext(field(account,"events"),JSON_C_TO_STRING_PLAIN)};
        if(ok) ok=command("INSERT INTO benchmark_journal SELECT $1,$2,(v->>'seq')::bigint,"
            "(v->>'at')::bigint,v FROM jsonb_array_elements($4::jsonb) v "
            "WHERE (v->>'seq')::bigint>$3::bigint",4,events_args);
    }
    if(ok)ok=persist_manual(snapshot,manual,stamp);
    // Keep the high-volume snapshots bounded. Journal and end-of-run balances are retained.
    if(ok&&hub.ticks++%3600==0) ok=command(
        "DELETE FROM research_frames WHERE ms<extract(epoch FROM now()-interval '7 days')*1000;"
        "DELETE FROM observations WHERE ms<extract(epoch FROM now()-interval '7 days')*1000",0,NULL);
    if(ok) ok=command("COMMIT",0,NULL);
    else command("ROLLBACK",0,NULL);
    if(ok){
        if(sample) hub.sampled=d->now;
        hub.saved=d->seq;
        for(int e=0;e<ENGINES;e++) hub.benchmark_saved[e]=snapshot->account[e].seq;
        hub.manual_saved=snapshot->manual.seq;
        atomic_store(&hub.manual_receipt_saved,snapshot->receipt_sequence);
        // Serve a rolling trace even on first page load, without copying it
        // through the execution queue or duplicating it in each SQL record.
        static struct {Time ms;double equity;} trace[300];
        static unsigned next,count;
        trace[next].ms=d->now;
        trace[next].equity=d->equity;
        next=(next+1)%300;
        if(count<300) count++;
        Json *history=json_object_new_array();
        for(unsigned k=0;k<count;k++){
            unsigned n=(next+300-count+k)%300;
            Json *point=json_object_new_object();
            puti(point,"t",trace[n].ms);putn(point,"y",trace[n].equity);
            json_object_array_add(history,point);
        }
        json_object_object_add(o,"curve",history);
        free(view);
        view=encode(o);
        pthread_mutex_lock(&hub.screen);
        free(hub.view);hub.view=view;
        hub.manual_screen=snapshot->manual;
        pthread_mutex_unlock(&hub.screen);
    }else free(view);
    json_object_put(o);
    return ok;
}
void push_snapshot(const Desk *d){
    unsigned head=atomic_load(&hub.in);
    if(head-atomic_load(&hub.out)>=BACKLOG){atomic_store(&hub.failed,true);return;}
    hub.pending[head%BACKLOG].reference=*d;
    for(int e=0;e<ENGINES;e++) hub.pending[head%BACKLOG].account[e]=hub.accounts[e];
    hub.pending[head%BACKLOG].manual=hub.manual;
    memcpy(hub.pending[head%BACKLOG].receipts,hub.manual_receipts,sizeof hub.manual_receipts);
    hub.pending[head%BACKLOG].receipt_sequence=hub.manual_receipt_sequence;
    atomic_store(&hub.in,head+1);
}
static void *save_loop(void *ignored){
    (void)ignored;
    for(;;){
        unsigned tail=atomic_load(&hub.out);
        if(tail!=atomic_load(&hub.in)){
            if(!persist(&hub.pending[tail%BACKLOG])){atomic_store(&hub.failed,true);return NULL;}
            atomic_store(&hub.out,tail+1);
        }else if(atomic_load(&hub.drain)&&tail==atomic_load(&hub.in)) break;
        else pause_ms(10);
    }
    return NULL;
}

#include "agents.inc"

typedef struct {char *bytes; size_t size;} Body;
static size_t write_body(char *buf,size_t size,size_t count,void *context){
    Body *b=context;
    if(!size||count>(BODY_LIMIT-b->size)/size) return 0;
    memcpy(b->bytes+b->size,buf,count*size);
    b->size+=count*size;
    return count*size;
}
static Json *download(CURL *curl,Body *b,const char *url){
    if(atomic_load(&hub.stop_read)) return NULL;
    b->size=0;
    curl_easy_setopt(curl,CURLOPT_URL,url);
    curl_easy_setopt(curl,CURLOPT_WRITEDATA,b);
    curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,write_body);
    curl_easy_setopt(curl,CURLOPT_NOSIGNAL,1L);
    curl_easy_setopt(curl,CURLOPT_TIMEOUT,7L);
    curl_easy_setopt(curl,CURLOPT_FAILONERROR,1L);
    if(curl_easy_perform(curl)!=CURLE_OK) return NULL;
    b->bytes[b->size]=0;
    return json_tokener_parse(b->bytes);
}
#define REST "https://futures.kraken.com/derivatives/api/v3/"
static void *public_loop(void *ignored){
    (void)ignored;
    CURL *curl=curl_easy_init();
    Body body={.bytes=malloc(BODY_LIMIT+1)};
    if(!curl||!body.bytes) atomic_store(&hub.failed,true);
    Time refresh=0;
    while(!atomic_load(&hub.stop_read)&&!data_failed()){
        Time now=utc_ms();
        if(now>=refresh){
            Json *doc=download(curl,&body,REST "instruments");
            Instrument result[NPAIR];
            bool ok=doc&&parse_instruments(doc,now,result);
            if(ok){
                pthread_mutex_lock(&hub.data);
                memcpy(hub.specs,result,sizeof result);
                pthread_mutex_unlock(&hub.data);
            }else if(!atomic_load(&hub.stop_read)) fprintf(stderr,"Perpetual specifications unavailable\n");
            json_object_put(doc);
            refresh=now+(ok?HOUR:15000);
        }
        pause_ms(100);
    }
    free(body.bytes);
    if(curl) curl_easy_cleanup(curl);
    return NULL;
}
void data_pump(Desk *d){
    if(pthread_mutex_trylock(&hub.data)) return;
    for(int i=0;i<NPAIR;i++){
        if(hub.progress[0][i].updated>d->pairs[i].progress.updated)
            d->pairs[i].progress=hub.progress[0][i];
        for(int e=0;e<ENGINES;e++){
            Desk *b=&hub.accounts[e];
            b->now=d->now;b->pairs[i].contract=hub.specs[i];
            b->pairs[i].progress=hub.progress[e][i];
            const Study *candidate=hub.active[e][i].tested?&hub.active[e][i]:&hub.outcome[e][i];
            if(atomic_load(&hub.enabled[e])&&candidate->tested>b->pairs[i].study.tested)
                publish_study(b,i,candidate);
        }
        Instrument *c=&d->pairs[i].contract;
        if(hub.specs[i].received>c->received){
            if(c->received&&(c->tick!=hub.specs[i].tick||c->lot!=hub.specs[i].lot)){
                atomic_store(&hub.failed,true);
                break;
            }
            *c=hub.specs[i];
            report(d,i,"Contract","Loaded lot, tick and margin schedule",0,0,0,0);
        }
    }
    pthread_mutex_unlock(&hub.data);
}
void data_benchmarks(const Desk *d){
    for(int e=0;e<ENGINES;e++) benchmark_step(&hub.accounts[e],d,atomic_load(&hub.enabled[e]));
    manual_step(&hub.manual,d);
    pump_manual();
}
bool data_failed(void){return atomic_load(&hub.failed);}

static enum MHD_Result http(void *context,struct MHD_Connection *c,const char *path,
    const char *method,const char *version,const char *upload,size_t *len,void **state){
    (void)context;(void)version;
    unsigned status=200;
    const char *data=NULL,*mime="application/json";
    char *owned=NULL;
    bool manual_route=!strcmp(path,"/api/manual/order");
    if(!strcmp(path,"/api/research/control")||(manual_route&&!strcmp(method,"POST"))){
        if(!strcmp(method,"POST")){
            if(!authorized(c)){status=401;data="{\"error\":\"Authentication required\"}";}
            else if(!*state){
                *state=calloc(1,sizeof(ControlRequest));return *state?MHD_YES:MHD_NO;
            }else if(*len){
                ControlRequest *request=*state;
                if(*len>sizeof request->body-1-request->size)request->overflow=true;
                else if(!request->overflow){memcpy(request->body+request->size,upload,*len);request->size+=*len;}
                *len=0;return MHD_YES;
            }else{
                ControlRequest *request=*state;
                const char *type=MHD_lookup_connection_value(c,MHD_HEADER_KIND,"Content-Type");
                Json *j=NULL;
                if(request->overflow)status=413;
                else if(!type||strncmp(type,"application/json",16))status=415;
                else{
                    struct json_tokener *tok=json_tokener_new();
                    j=json_tokener_parse_ex(tok,request->body,(int)request->size);
                    bool valid=json_tokener_get_error(tok)==json_tokener_success;
                    size_t end=json_tokener_get_parse_end(tok);
                    for(size_t k=end;k<request->size;k++)if(!strchr(" \r\n\t",request->body[k]))valid=false;
                    status=valid?(manual_route?accept_manual(j,&owned):update_control(j)):400;json_tokener_free(tok);
                }
                json_object_put(j);
                if(owned)data=owned;
                else if(status!=200)data="{\"error\":\"Request rejected\"}";
            }
        }else if(strcmp(method,"GET")){status=405;data="{}";}
        if(status==200&&!manual_route){Json *j=control_json();owned=encode(j);json_object_put(j);data=owned;}
    }
    if(!strcmp(method,"GET")&&(!strcmp(path,"/api/manual/quote")||manual_route)){
        if(!authorized(c)){status=401;data="{\"error\":\"Authentication required\"}";}
        else{status=manual_route?manual_status_http(c,&owned):manual_quote_http(c,&owned);data=owned;}
    }
    pthread_mutex_lock(&hub.screen);
    if(data){} // Control responses are already authenticated and sanitized.
    else if(strcmp(method,"GET")){status=405;data="{}";}
    else if(!strcmp(path,"/")){mime="text/html; charset=utf-8";data=hub.assets[0];}
    else if(!strcmp(path,"/screen.css")){mime="text/css";data=hub.assets[1];}
    else if(!strcmp(path,"/terminal.js")){mime="text/javascript";data=hub.assets[2];}
    else if(!strcmp(path,"/api/state")) data=hub.view;
    else if(!strcmp(path,"/api/research/candidates")){
        const char *engine=MHD_lookup_connection_value(c,MHD_GET_ARGUMENT_KIND,"engine");
        const char *symbol=MHD_lookup_connection_value(c,MHD_GET_ARGUMENT_KIND,"symbol");
        int e=-1,i=-1;
        for(int k=0;engine&&k<ENGINES;k++)if(!strcmp(engine,engines[k]))e=k;
        for(int k=0;symbol&&k<NPAIR;k++)if(!strcmp(symbol,symbols[k]))i=k;
        if(e<0||i<0){status=400;data="{\"error\":\"Valid engine and symbol required\"}";}
        else if(hub.candidates[e][i])data=hub.candidates[e][i];
        else{status=202;data="{\"state\":\"waiting_for_training_checkpoint\",\"candidate_audit\":[]}";}
    }
    else if(!strcmp(path,"/healthz")){
        if(!data_failed()&&hub.view) data="{\"storage\":\"ok\"}";
    }else {status=404;data="{}";}
    if(!data){status=503;data="{\"error\":\"waiting for ledger\"}";}
    struct MHD_Response *r=MHD_create_response_from_buffer(strlen(data),(void *)data,MHD_RESPMEM_MUST_COPY);
    pthread_mutex_unlock(&hub.screen);
    free(owned);
    if(!r) return MHD_NO;
    MHD_add_response_header(r,"Content-Type",mime);
    MHD_add_response_header(r,"Cache-Control","no-store");
    MHD_add_response_header(r,"Content-Security-Policy","default-src 'self'; object-src 'none'; frame-ancestors 'none'; base-uri 'none'");
    MHD_add_response_header(r,"X-Content-Type-Options","nosniff");
    enum MHD_Result result=MHD_queue_response(c,status,r);
    MHD_destroy_response(r);
    return result;
}
bool data_start(Desk *d){
    if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK) return false;
    const char *files[]={"ui/index.html","ui/screen.css","ui/terminal.js"};
    for(int i=0;i<3;i++) if(!(hub.assets[i]=read_file(files[i]))) return false;
    if(!begin_run()||!load_control(hub.db)||!load_qualification(hub.db)) return false;
    hub.limits=d->cfg;
    reset(&hub.manual,d->cfg,d->start);hub.manual.discretionary=true;
    const char *manual_run[]={hub.run};
    if(!command("UPDATE manual_commands SET status='abandoned',reason='Paper run ended before completion' "
        "WHERE run<>$1 AND status IN('received','queued')",1,manual_run))return false;
    for(int e=0;e<ENGINES;e++){
        reset(&hub.accounts[e],d->cfg,d->start);
        for(int i=0;i<NPAIR;i++) research_status(e,i,"Collecting training history");
    }
    hub.http=MHD_start_daemon(MHD_USE_INTERNAL_POLLING_THREAD,3001,NULL,NULL,http,NULL,
        MHD_OPTION_NOTIFY_COMPLETED,request_done,NULL,
        MHD_OPTION_CONNECTION_LIMIT,(unsigned)48,MHD_OPTION_CONNECTION_TIMEOUT,(unsigned)8,MHD_OPTION_END);
    if(!hub.http) return false;
    hub.limits=d->cfg;
    if(pthread_create(&hub.writer,NULL,save_loop,NULL)) return false;
    if(pthread_create(&hub.reader,NULL,public_loop,NULL)) return false;
    if(pthread_create(&hub.researcher,NULL,research_loop,NULL)) return false;
    report(d,-1,"Run started","Linear perpetual simulation",0,0,0,0);
    fprintf(stderr,"Meridian paper run %s, state %zu bytes, queue %zu bytes\n",hub.run,sizeof *d,sizeof hub.pending);
    return true;
}
void data_stop(Desk *d){
    MHD_stop_daemon(hub.http);
    atomic_store(&hub.stop_read,true);
    if(!data_failed()) push_snapshot(d);
    atomic_store(&hub.drain,true);
    pthread_join(hub.writer,NULL);
    pthread_join(hub.researcher,NULL);
    const char *a[]={hub.run,data_failed()?"failed":"ended"};
    if(!command("UPDATE runs SET ended=now(),status=$2 WHERE id=$1",2,a)) atomic_store(&hub.failed,true);
    PQfinish(hub.db);
    pthread_join(hub.reader,NULL);
    curl_global_cleanup();
    for(int i=0;i<3;i++) free(hub.assets[i]);
    free(hub.view);
    for(int e=0;e<ENGINES;e++)for(int i=0;i<NPAIR;i++)free(hub.candidates[e][i]);
}
