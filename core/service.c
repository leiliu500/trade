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

#define BACKLOG 32
#define BODY_LIMIT (4U*1024*1024)
static struct {
    pthread_t writer, reader;
    pthread_mutex_t data, screen;
    _Atomic bool failed, stop_read, drain;
    _Atomic unsigned in,out;
    Desk pending[BACKLOG];
    Instrument specs[NPAIR];
    Time option_time, saved_option, sampled;
    char *raw_options,*view,*options;
    char *assets[3];
    PGconn *db;
    struct MHD_Daemon *http;
    char run[24];
    int64_t id;
    uint64_t saved;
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
static bool persist(Desk *d){
    if(d->seq-hub.saved>AUDIT){fprintf(stderr,"Journal overflow\n");return false;}
    Json *o=summary(d,hub.id);
    Json *events=field(o,"events");
    char *new_options=NULL;
    pthread_mutex_lock(&hub.data);
    Time updated=hub.option_time;
    if(updated>hub.saved_option) new_options=strdup(hub.raw_options);
    pthread_mutex_unlock(&hub.data);
    puti(o,"options_asof",updated);
    char *view=encode(o);
    char stamp[32],last[32],asof[32];
    snprintf(stamp,sizeof stamp,"%lld",(long long)d->now);
    snprintf(last,sizeof last,"%llu",(unsigned long long)hub.saved);
    snprintf(asof,sizeof asof,"%lld",(long long)updated);
    bool ok=view&&command("BEGIN",0,NULL);
    const char *a[]={hub.run,stamp,view};
    const char *latest[]={hub.run,view};
    if(ok) ok=command("UPDATE runs SET snapshot=$2::jsonb WHERE id=$1",2,latest);
    bool sample=d->now-hub.sampled>=5000||d->seq!=hub.saved;
    if(ok&&sample) ok=command(
        "INSERT INTO observations SELECT $1,$2,($3::jsonb->>'equity')::float8,$3::jsonb-'events' "
        "ON CONFLICT(run,ms) DO UPDATE SET state=excluded.state,equity=excluded.equity",3,a);
    if(ok&&d->seq>hub.saved){
        const char *args[]={hub.run,last,json_object_to_json_string_ext(events,JSON_C_TO_STRING_PLAIN)};
        ok=command("INSERT INTO journal SELECT $1,(v->>'seq')::bigint,(v->>'at')::bigint,v "
                   "FROM jsonb_array_elements($3::jsonb) v WHERE (v->>'seq')::bigint>$2::bigint",3,args);
    }
    if(ok&&new_options){
        const char *opts[]={hub.run,asof,new_options};
        ok=command("INSERT INTO volatility VALUES($1,$2,$3::jsonb)",3,opts);
    }
    // Keep the high-volume snapshots bounded. Journal and end-of-run balances are retained.
    if(ok&&hub.ticks++%3600==0) ok=command(
        "DELETE FROM observations WHERE ms<extract(epoch FROM now()-interval '7 days')*1000;"
        "DELETE FROM volatility WHERE ms<extract(epoch FROM now()-interval '3 days')*1000",0,NULL);
    if(ok) ok=command("COMMIT",0,NULL);
    else command("ROLLBACK",0,NULL);
    if(ok){
        if(sample) hub.sampled=d->now;
        hub.saved=d->seq;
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
        if(new_options){free(hub.options);hub.options=new_options;hub.saved_option=updated;}
        pthread_mutex_unlock(&hub.screen);
    }else{free(view);free(new_options);}
    json_object_put(o);
    return ok;
}
void push_snapshot(const Desk *d){
    unsigned head=atomic_load(&hub.in);
    if(head-atomic_load(&hub.out)>=BACKLOG){atomic_store(&hub.failed,true);return;}
    hub.pending[head%BACKLOG]=*d;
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
    Time refresh=0,chain=0;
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
        if(now>=chain){
            Json *a=download(curl,&body,REST "instruments?contractType=options");
            Json *b=download(curl,&body,REST "tickers?contractType=options");
            Json *o=a&&b?options_view(a,b,utc_ms()):NULL;
            if(o){
                char *body_copy=encode(o);
                if(body_copy){
                    pthread_mutex_lock(&hub.data);
                    free(hub.raw_options);hub.raw_options=body_copy;
                    hub.option_time=json_object_get_int64(field(o,"asof"));
                    pthread_mutex_unlock(&hub.data);
                }
            }else if(!atomic_load(&hub.stop_read)) fprintf(stderr,"Options snapshot unavailable\n");
            json_object_put(o); json_object_put(a); json_object_put(b);
            chain=now+60000;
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
bool data_failed(void){return atomic_load(&hub.failed);}

static enum MHD_Result http(void *context,struct MHD_Connection *c,const char *path,
    const char *method,const char *version,const char *upload,size_t *len,void **state){
    (void)context;(void)version;(void)upload;(void)len;(void)state;
    unsigned status=200;
    const char *data=NULL,*mime="application/json";
    pthread_mutex_lock(&hub.screen);
    if(strcmp(method,"GET")){status=405;data="{}";}
    else if(!strcmp(path,"/")){mime="text/html; charset=utf-8";data=hub.assets[0];}
    else if(!strcmp(path,"/screen.css")){mime="text/css";data=hub.assets[1];}
    else if(!strcmp(path,"/terminal.js")){mime="text/javascript";data=hub.assets[2];}
    else if(!strcmp(path,"/api/state")) data=hub.view;
    else if(!strcmp(path,"/api/options")) data=hub.options?hub.options:"{\"asof\":0,\"chain\":[]}";
    else if(!strcmp(path,"/healthz")){
        if(!data_failed()&&hub.view) data="{\"storage\":\"ok\"}";
    }else {status=404;data="{}";}
    if(!data){status=503;data="{\"error\":\"waiting for ledger\"}";}
    struct MHD_Response *r=MHD_create_response_from_buffer(strlen(data),(void *)data,MHD_RESPMEM_MUST_COPY);
    pthread_mutex_unlock(&hub.screen);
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
    if(!begin_run()) return false;
    hub.http=MHD_start_daemon(MHD_USE_INTERNAL_POLLING_THREAD,3001,NULL,NULL,http,NULL,
        MHD_OPTION_CONNECTION_LIMIT,(unsigned)48,MHD_OPTION_CONNECTION_TIMEOUT,(unsigned)8,MHD_OPTION_END);
    if(!hub.http) return false;
    if(pthread_create(&hub.writer,NULL,save_loop,NULL)) return false;
    if(pthread_create(&hub.reader,NULL,public_loop,NULL)) return false;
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
    const char *a[]={hub.run,data_failed()?"failed":"ended"};
    if(!command("UPDATE runs SET ended=now(),status=$2 WHERE id=$1",2,a)) atomic_store(&hub.failed,true);
    PQfinish(hub.db);
    pthread_join(hub.reader,NULL);
    curl_global_cleanup();
    for(int i=0;i<3;i++) free(hub.assets[i]);
    free(hub.view);free(hub.options);free(hub.raw_options);
}
