#include "perp.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <math.h>
#include <errno.h>
#include <limits.h>

static volatile sig_atomic_t stop_requested;
static void on_signal(int sig) {(void)sig;stop_requested=1;}
static void usage(void) {
    puts("PerpLab: C17 Kraken linear perpetuals LOCAL PAPER trading\n"
         "Usage: build/perp paper|replay|bench|report [options]\n"
         "  --config PATH          configuration (default config/paper.json)\n"
         "  --db PATH              persistent SQLite memory (:memory: for ephemeral)\n"
         "  --steps N              attempts/ticks (paper default unlimited; replay 600)\n"
         "  --deterministic on|off  override deterministic entry agent\n"
         "  --ai on|off             override AI entry agent\n"
         "  --input PATH           replay a recorded CSV (otherwise synthetic fixture)\n"
         "  --record PATH          write normalized ticks to a NEW CSV in paper mode\n"
         "  --quiet                print only fills and summary\n"
         "No exchange order submission or real-money mode exists.");
}
static void summary(const Engine *e,const char *source,uint64_t request_ns,uint64_t decision_ns,uint64_t durable_ns) {
    printf("{\"source\":\"%s\",\"ticks\":%llu,\"entries\":%llu,\"exits\":%llu,\"blocked\":%llu,\"position\":%d,\"qty\":%.8f,\"balance\":%.8f,\"equity\":%.8f,\"realized_net\":%.8f,\"fees\":%.8f,\"funding\":%.8f,\"halted\":%s,\"last_http_ms\":%.3f,\"last_decision_ns\":%llu,\"last_durable_ms\":%.3f}\n",
        source,(unsigned long long)e->ticks,(unsigned long long)e->entries,(unsigned long long)e->exits,(unsigned long long)e->blocked,
        e->side,e->qty,e->balance,engine_equity(e,e->last_mark),e->realized,e->fees,e->funding,e->halted?"true":"false",
        (double)request_ns/1e6,(unsigned long long)decision_ns,(double)durable_ns/1e6);
}
static void print_event(const Event *v) {
    printf("{\"fill\":\"%s\",\"time_ms\":%llu,\"side\":\"%s\",\"skill\":\"%s\",\"price\":%.8f,\"qty\":%.8f,\"fee\":%.8f,\"net\":%.8f,\"reason\":\"%s\",\"entry_agent\":\"%s\",\"decision_agent\":\"%s\",\"ai_influence\":\"%s\"}\n",
        v->kind==1?"open":"close",(unsigned long long)v->time_ms,v->side>0?"buy":"sell",skill_name(v->skill),v->price,v->qty,v->fee,v->net,v->reason,
        agent_name(v->entry_agent),agent_name(v->decision_agent),ai_influence_name(v->ai_influence));
}
static Tick synthetic(uint64_t n) {
    double mid=50000+80*sin((double)n*.06)+20*sin((double)n*.21);
    uint64_t ms=UINT64_C(1800000000000)+n*1000;
    return (Tick){.time_ms=ms,.received_ms=ms,.bid=mid-.5,.ask=mid+.5,
        .bid_size=1+.6*sin((double)n*.06),.ask_size=1-.6*sin((double)n*.06),.mark=mid,.funding_hourly=.00001};
}
static int compare_ns(const void *a,const void *b) {uint64_t x=*(const uint64_t *)a,y=*(const uint64_t *)b;return (x>y)-(x<y);}
static int bench(const Config *c,const Knowledge *k) {
    const size_t n=200000;uint64_t *times=malloc(n*sizeof(*times));if(!times)return 1;
    Engine e;engine_init(&e,c);Instrument i={.qty_step=.0001,.tick_size=1,.contract_size=1};
    uint64_t total=0;for(size_t j=0;j<n;j++) {
        if(j%1000==0)engine_init(&e,c);
        Tick t=synthetic(j);uint64_t begin=monotonic_ns();Event v=engine_step(&e,c,k,&i,&t,NULL);times[j]=monotonic_ns()-begin;total+=times[j];(void)v;
    }
    qsort(times,n,sizeof(*times),compare_ns);
    printf("{\"benchmark\":\"engine_step_only\",\"samples\":%zu,\"mean_ns\":%llu,\"p50_ns\":%llu,\"p95_ns\":%llu,\"p99_ns\":%llu,\"max_ns\":%llu,\"excludes\":\"HTTP, JSON parsing, AI, persistence, scheduling and paper fill logging\"}\n",n,(unsigned long long)(total/n),(unsigned long long)times[n/2],(unsigned long long)times[n*95/100],(unsigned long long)times[n*99/100],(unsigned long long)times[n-1]);
    free(times);return 0;
}
static int parse_bool(const char *s) {return !strcmp(s,"on")?1:!strcmp(s,"off")?0:-1;}
static bool copy_arg(char *out,size_t size,const char *s) {if(strlen(s)>=size)return false;strcpy(out,s);return true;}
int main(int argc,char **argv) {
    if(argc<2||!strcmp(argv[1],"--help")) {usage();return argc<2?1:0;}
    const char *mode=argv[1],*config_path="config/paper.json",*db_override=NULL,*input_path=NULL,*record_path=NULL;
    bool paper=!strcmp(mode,"paper"),replay=!strcmp(mode,"replay"),quiet=false;
    if(!paper&&!replay&&strcmp(mode,"bench")&&strcmp(mode,"report")) {usage();return 1;}
    int steps=paper?0:600,det_override=-1,ai_override=-1;
    for(int n=2;n<argc;n++) {
        if(!strcmp(argv[n],"--quiet")) {quiet=true;continue;}
        if(n+1>=argc) {fprintf(stderr,"missing option value\n");return 1;}
        const char *flag=argv[n],*value=argv[++n];
        if(!strcmp(flag,"--config"))config_path=value;
        else if(!strcmp(flag,"--db"))db_override=value;
        else if(!strcmp(flag,"--input"))input_path=value;
        else if(!strcmp(flag,"--record"))record_path=value;
        else if(!strcmp(flag,"--deterministic")) {det_override=parse_bool(value);if(det_override<0)return 1;}
        else if(!strcmp(flag,"--ai")) {ai_override=parse_bool(value);if(ai_override<0)return 1;}
        else if(!strcmp(flag,"--steps")) {char *end=NULL;errno=0;long v=strtol(value,&end,10);if(errno||!value[0]||*end||v<0||v>INT_MAX)return 1;steps=(int)v;}
        else {fprintf(stderr,"unknown option: %s\n",flag);return 1;}
    }
    if((input_path&&!replay)||(record_path&&!paper)) {fprintf(stderr,"--input requires replay; --record requires paper\n");return 1;}
    Config c;config_defaults(&c);char err[512]={0};
    if(config_load(&c,config_path,err,sizeof(err))) {fprintf(stderr,"%s\n",err);return 1;}
    if(det_override>=0)c.deterministic=det_override;
    if(ai_override>=0)c.ai=ai_override;
    const char *database_env=getenv("PERPLAB_DATABASE_URL");
    if(database_env&&database_env[0]&&!copy_arg(c.db,sizeof(c.db),database_env))return 1;
    if(db_override&&!copy_arg(c.db,sizeof(c.db),db_override))return 1;
    if(config_validate(&c,err,sizeof(err))) {fprintf(stderr,"%s\n",err);return 1;}
    if(!strcmp(mode,"report"))return memory_report(c.db)?1:0;
    Knowledge k;knowledge_defaults(&k);
    if(knowledge_load(&k,c.knowledge,err,sizeof(err))) {fprintf(stderr,"%s\n",err);return 1;}
    if(!strcmp(mode,"bench")) {if(c.ai) {fprintf(stderr,"benchmark excludes AI; use --ai off\n");return 1;}return bench(&c,&k);}
    if(replay&&c.ai) {fprintf(stderr,"AI network calls are not replayable; use --ai off. AI decisions are tested using explicit fixtures.\n");return 1;}
    if(replay&&!db_override)strcpy(c.db,":memory:");
    if(replay&&!input_path&&strcmp(c.symbol,"PF_XBTUSD")) {fprintf(stderr,"synthetic fixture is PF_XBTUSD only\n");return 1;}
    if(curl_global_init(CURL_GLOBAL_DEFAULT))return 1;
    signal(SIGINT,on_signal);signal(SIGTERM,on_signal);setvbuf(stdout,NULL,_IOLBF,0);
    Engine e;engine_init(&e,&c);Market market={0};Memory memory={.lock_fd=-1};AIWorker ai={0};
    EngineLatency latencies={.started_ms=realtime_ms()};
    char audit_run[64];snprintf(audit_run,sizeof(audit_run),"production-%llu",(unsigned long long)monotonic_ns());
    Instrument instrument={.qty_step=.0001,.tick_size=1,.contract_size=1};FILE *input=NULL,*record=NULL;Stream *stream=NULL;
    const char *source=paper?"kraken-unified-ws-paper":input_path?"recorded-replay":"synthetic-replay";
    int status=1;uint64_t request_ns=0,decision_ns=0,durable_ns=0;bool opened=false;
    if(input_path) {
        input=fopen(input_path,"r");char line[256],symbol[32];int used=0;
        if(!input||!fgets(line,sizeof(line),input)||sscanf(line,"# perplab,%31[^,],%lf,%lf%n",symbol,&instrument.qty_step,&instrument.tick_size,&used)!=3||
           (line[used]!='\n'&&line[used]!=0)||strcmp(symbol,c.symbol)||!isfinite(instrument.qty_step)||!isfinite(instrument.tick_size)||instrument.qty_step<=0||instrument.tick_size<=0) {fprintf(stderr,"invalid replay instrument header\n");goto cleanup;}
    }
    if(paper) {
        if(market_init(&market)||market_instrument(&market,c.symbol,&instrument,err,sizeof(err))) {fprintf(stderr,"market startup failed: %s\n",err);goto cleanup;}
        Tick reference;
        if(market_tick(&market,c.symbol,&reference,err,sizeof(err))) {fprintf(stderr,"initial funding/status reference failed: %s\n",err);goto cleanup;}
        stream=stream_start(c.symbol,&reference);if(!stream) {fprintf(stderr,"cannot start WebSocket feed\n");goto cleanup;}
        if(record_path) {record=fopen(record_path,"wx");if(!record) {perror("new recording");goto cleanup;}
            fprintf(record,"# perplab,%s,%.10g,%.10g\n",c.symbol,instrument.qty_step,instrument.tick_size);}
    }
    if(memory_open(&memory,c.db,source,&c,&e,err,sizeof(err))) {fprintf(stderr,"%s\n",err);goto cleanup;}opened=true;
    Config base_config=c;Knowledge base_knowledge=k;int64_t policy_version=0;
    if(paper&&memory.pg) {
        if(policy_store_baseline(&memory,&c,&k)) {fprintf(stderr,"cannot record baseline policy\n");goto cleanup;}
        char body[8192];int64_t restored=0;int found=policy_read(&memory,true,0,&restored,body,sizeof(body));
        if(found<0||(found&&policy_validate(body,&base_config,&base_knowledge,&c,&k,err,sizeof(err)))) {fprintf(stderr,"cannot restore applied policy\n");goto cleanup;}
        if(found)policy_version=restored;
    }
    if(ai_start(&ai,&c,err,sizeof(err))) {fprintf(stderr,"%s\n",err);goto cleanup;}
    printf("PerpLab LOCAL PAPER source=%s symbol=%s deterministic=%s ai=%s qty_step=%.8g tick_size=%.8g resumed_entries=%llu\n",source,c.symbol,c.deterministic?"on":"off",c.ai?"on":"off",instrument.qty_step,instrument.tick_size,(unsigned long long)e.entries);
    status=0;uint64_t last_tick_ns=monotonic_ns(),last_telemetry_ns=0,last_policy_ns=0;bool supervised_ready=true;
    for(uint64_t n=0;!stop_requested&&(!steps||n<(uint64_t)steps);n++) {
        if(paper&&memory.pg&&!e.side&&monotonic_ns()-last_policy_ns>=UINT64_C(5000000000)) {
            char body[8192];int64_t proposed=0;last_policy_ns=monotonic_ns();
            int found=policy_read(&memory,false,policy_version,&proposed,body,sizeof(body));
            if(found<0) {fprintf(stderr,"policy lookup failed; stopping\n");status=1;break;}
            if(found) {
                Config candidate;Knowledge candidate_k;
                if(policy_validate(body,&base_config,&base_knowledge,&candidate,&candidate_k,err,sizeof(err))) {
                    if(policy_ack(&memory,proposed,"rejected",err)) {status=1;break;}
                } else {
                    ai_stop(&ai);
                    if(memory.pg&&audit_requests(memory.pg,audit_run,"production",policy_version,&ai)) {fprintf(stderr,"AI request audit commit failed\n");status=1;break;}
                    if(ai_start(&ai,&candidate,err,sizeof(err))) {
                        if(policy_ack(&memory,proposed,"rejected","AI worker could not start")||ai_start(&ai,&c,err,sizeof(err))) {status=1;break;}
                    } else {
                        if(policy_ack(&memory,proposed,"applied","Validated and applied while flat")) {status=1;break;}
                        c=candidate;k=candidate_k;policy_version=proposed;last_telemetry_ns=0;
                        printf("Supervisor policy %lld applied while flat; risk limits unchanged\n",(long long)policy_version);
                    }
                }
            }
            int ready=policy_supervised_ready(&memory,policy_version);
            if(ready<0) {fprintf(stderr,"supervisor heartbeat lookup failed; stopping\n");status=1;break;}
            supervised_ready=ready;
        }
        Tick t;
        if(paper) {
            if(!stream_next(stream,&t)) {
                if(monotonic_ns()-last_tick_ns>UINT64_C(90000000000)) {fprintf(stderr,"no streaming quotes for 90s; stopping for service restart, position retained\n");status=1;break;}
                n--;continue;
            }
            last_tick_ns=monotonic_ns();request_ns=0;
        } else if(input) {
            char line[512],extra;unsigned long long stamp;
            if(!fgets(line,sizeof(line),input)) {if(ferror(input))status=1;break;}
            memset(&t,0,sizeof(t));int count=sscanf(line,"%llu,%lf,%lf,%lf,%lf,%lf,%lf %c",&stamp,&t.bid,&t.ask,&t.bid_size,&t.ask_size,&t.mark,&t.funding_hourly,&extra);
            if(count!=7) {fprintf(stderr,"malformed replay tick\n");status=1;break;}
            t.time_ms=t.received_ms=(uint64_t)stamp;
        } else t=synthetic(n);
        bool valid=tick_valid(&t,&c,e.last_ms);
        if(record&&valid&&!t.suspended&&!t.post_only) {
            if(fprintf(record,"%llu,%.17g,%.17g,%.17g,%.17g,%.17g,%.17g\n",(unsigned long long)t.time_ms,t.bid,t.ask,t.bid_size,t.ask_size,t.mark,t.funding_hourly)<0||fflush(record)) {fprintf(stderr,"recording write failed\n");status=1;break;}
        }
        Advice advice=ai_latest(&ai);
        Config decision_config=c;
        Engine before=e;
        if(!supervised_ready)decision_config.deterministic=decision_config.ai=false;
        uint64_t start=monotonic_ns();Event v=engine_step(&e,&decision_config,&k,&instrument,&t,&advice);decision_ns=monotonic_ns()-start;v.decision_ns=decision_ns;v.policy_version=policy_version;
        latency_record(&latencies.decision,decision_ns>=v.execution_ns?decision_ns-v.execution_ns:0,realtime_ms());
        if(!supervised_ready&&!e.side&&!v.kind&&!strcmp(v.reason,"agents_disabled"))snprintf(v.reason,sizeof(v.reason),"supervisor_unavailable");
        if(memory.pg&&valid) {v.audit=opportunity_payload(&before,&e,&decision_config,&k,&instrument,&t,&advice,&v);v.audit_run=audit_run;}
        start=monotonic_ns();
        int saved=memory_save(&memory,&e,&t,&v);if(v.audit)json_object_put(v.audit);v.audit=NULL;
        if(saved) {fprintf(stderr,"durable commit failed; stopped, uncommitted state will not be reused\n");status=1;break;}
        uint64_t committed_ns=monotonic_ns();durable_ns=committed_ns-start;
        latency_fill(&latencies,&v,&t,committed_ns,durable_ns,realtime_ms());
        if(memory.pg&&audit_requests(memory.pg,audit_run,"production",policy_version,&ai)) {fprintf(stderr,"AI request audit unavailable; stopping to preserve trace completeness\n");status=1;break;}
        if(memory.pg&&(v.kind||monotonic_ns()-last_telemetry_ns>=UINT64_C(1000000000))) {
            if(pg_telemetry_save(&memory,&e,&c,&k,&t,&v,&ai,durable_ns,&latencies))
                fprintf(stderr,"dashboard telemetry unavailable; account state remains committed\n");
            last_telemetry_ns=monotonic_ns();
        }
        if(v.kind)print_event(&v);
        if(valid)ai_submit(&ai,&e,&t);
        if(!quiet&&n%10==0) {printf("decision=%s pulse=%.3f recoil=%.3f spread_bps=%.3f\n",v.reason,e.features.pulse,e.features.recoil,e.features.spread_bps);summary(&e,source,request_ns,decision_ns,durable_ns);}
    }
    summary(&e,source,request_ns,decision_ns,durable_ns);
    if(ai.started) {ai_stop(&ai);if(memory.pg&&audit_requests(memory.pg,audit_run,"production",policy_version,&ai))status=1;printf("ai_requests=%llu ai_failures=%llu\n",(unsigned long long)ai.requests,(unsigned long long)ai.failures);}
cleanup:
    stream_stop(stream);
    if(ai.started)ai_stop(&ai);
    if(opened)memory_close(&memory);
    if(input)fclose(input);
    if(record&&fclose(record))status=1;
    market_destroy(&market);curl_global_cleanup();return status;
}
