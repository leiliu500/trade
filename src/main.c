#define _POSIX_C_SOURCE 200809L
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <time.h>
#include <errno.h>
#include <math.h>

static volatile sig_atomic_t stop_requested;
static void stop(int sig){(void)sig;stop_requested=1;}
static void measured_step(Engine *e,int64_t ts) {
    uint64_t begin=mono_ns();engine_step(e,ts);uint64_t ns=mono_ns()-begin;
    e->last_ns=ns;e->total_ns+=ns;e->steps++;if(ns>e->max_ns)e->max_ns=ns;
}
int replay_run(App *a,const char *path) {
    FILE *f=fopen(path,"r");if(!f){perror(path);return 1;}
    char line[1024];int line_no=0,mask=0;int64_t previous=0;
    a->engine.connected=a->engine.exchange_online=true;
    while(fgets(line,sizeof(line),f)) {
        line_no++;if(line[0]=='#'||line[0]=='\n'||!strncmp(line,"timestamp_ms,",13))continue;
        long long ts=0;char symbol[12]={0},tail;Quote q={0};double buys=0,sells=0;
        int n=sscanf(line,"%lld,%11[^,],%lf,%lf,%lf,%lf,%lf,%lf %c",&ts,symbol,&q.bid,&q.ask,&q.bid_qty,&q.ask_qty,&buys,&sells,&tail);
        int i=market_index(symbol);
        if(n!=8||i<0||ts<=0||ts<previous||!isfinite(buys)||!isfinite(sells)||buys<0||sells<0)goto invalid;
        if(ts!=previous){if(previous)measured_step(&a->engine,previous);mask=0;}
        if(mask&(1<<i))goto invalid;
        q.ts=ts;if(!engine_quote(&a->engine,i,q))goto invalid;
        engine_trade(&a->engine,i,buys,true);engine_trade(&a->engine,i,sells,false);
        previous=ts;mask|=1<<i;continue;
invalid:
        fprintf(stderr,"Invalid or out-of-order CSV row %d\n",line_no);fclose(f);return 1;
    }
    bool failed=ferror(f);fclose(f);if(failed||!previous){fprintf(stderr,"Empty or unreadable replay\n");return 1;}
    measured_step(&a->engine,previous);
    a->running=false;
    engine_event(&a->engine,"replay_end","Replay finished; open positions marked at estimated liquidation value, not force-filled");
    return 0;
}
static void usage(const char *name) {
    printf("Usage: %s [--demo] [--seconds N] [--no-db] [--no-http]\n       %s --replay file.csv\nDefault: paper trading on live Kraken BTC/USD and ETH/USD. No private API or real orders.\n",name,name);
}
int main(int argc,char **argv) {
    bool no_db=false,no_http=false;const char *replay=NULL;
    const char *mode=getenv("FEED_MODE");if(!mode)mode="kraken";long seconds=0;
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"--demo"))mode="demo";
        else if(!strcmp(argv[i],"--no-db"))no_db=true;
        else if(!strcmp(argv[i],"--no-http"))no_http=true;
        else if(!strcmp(argv[i],"--replay")&&i+1<argc){replay=argv[++i];mode="replay";no_db=no_http=true;}
        else if(!strcmp(argv[i],"--seconds")&&i+1<argc){char *end;seconds=strtol(argv[++i],&end,10);if(*end||seconds<1||seconds>86400){usage(argv[0]);return 2;}}
        else if(!strcmp(argv[i],"--help")){usage(argv[0]);return 0;}
        else {usage(argv[0]);return 2;}
    }
    if(!replay&&strcmp(mode,"kraken")&&strcmp(mode,"demo")){fprintf(stderr,"FEED_MODE must be kraken or demo\n");return 2;}
    Config config=config_default();if(!config_load(&config))return 2;
    App *a=calloc(1,sizeof(*a));if(!a)return 1;
    pthread_mutex_init(&a->lock,NULL);pthread_mutex_init(&a->db_lock,NULL);
    engine_init(&a->engine,config);a->engine.now=wall_ms();a->running=true;snprintf(a->mode,sizeof(a->mode),"%s",mode);
    engine_event(&a->engine,"session_start",replay?"CSV replay session":"Paper session started; no real orders are sent");
    if(replay) {
        int rc=replay_run(a,replay);json_object *s=app_snapshot(a,true);puts(json_object_to_json_string_ext(s,JSON_C_TO_STRING_PLAIN));json_object_put(s);free(a);return rc;
    }
    int rc=0;
    if(!no_db) {
        const char *url=getenv("DATABASE_URL");
        if(!url){fprintf(stderr,"Set DATABASE_URL or explicitly use --no-db\n");free(a);return 2;}
        if(!db_open(a,url)||!persistence_start(a)){db_close(a,"failed");free(a);return 1;}
    }
    app_publish(a);
    const char *p=getenv("PORT");char *end=NULL;long port=p?strtol(p,&end,10):8080;
    if(port<1||port>65535||(end&&*end)){fprintf(stderr,"Invalid PORT\n");rc=2;goto cleanup;}
    if(!no_http&&!http_start(a,(unsigned short)port)){fprintf(stderr,"HTTP server failed\n");rc=1;goto cleanup;}
    signal(SIGINT,stop);signal(SIGTERM,stop);signal(SIGPIPE,SIG_IGN);
    struct lws_context *ctx=!strcmp(mode,"kraken")?feed_start(a):NULL;
    if(!strcmp(mode,"kraken")&&!ctx){rc=1;goto cleanup;}
    fprintf(stderr,"Paper engine started: mode=%s, decision=%d ms, port=%ld, state=%zu bytes, queue=%zu bytes\n",mode,config.decision_ms,port,sizeof(Engine),no_db?0:sizeof(PersistQueue));
    uint64_t start=mono_ns(),next=start,last_publish=0,last_persist=0;
    int demo_step=-1;
    while(!stop_requested && (!seconds || mono_ns()-start<(uint64_t)seconds*1000000000)) {
        if(atomic_load(&a->storage_failed)){engine_event(&a->engine,"storage_failure","Persistence failed; stopping paper engine");rc=1;break;}
        if(ctx)feed_poll(ctx,a);
        else {struct timespec pause={0,1000000};nanosleep(&pause,NULL);}
        uint64_t now=mono_ns();int64_t wall=wall_ms();
        if(!ctx) {
            int step=(int)((now-start)/1000000000);
            if(step!=demo_step){demo_tick(&a->engine,wall,step);demo_step=step;}
        }
        if(now>=next) {
            measured_step(&a->engine,wall);next=now+(uint64_t)config.decision_ms*1000000;
            if(now-last_publish>=100000000){app_publish(a);last_publish=now;}
            if(now-last_persist>=1000000000) {
                if(!persistence_enqueue(a)){a->engine.halted=true;engine_event(&a->engine,"storage_overflow","Persistence queue full; stopping to avoid unrecorded decisions");rc=1;break;}
                last_persist=now;
            }
        }
    }
    if(ctx)lws_context_destroy(ctx);
cleanup:
    a->running=false;
    engine_event(&a->engine,"session_stop","Session stopped; open paper inventory retained in final snapshot");
    app_publish(a);http_stop(a);persistence_stop(a);
    if(a->db && atomic_load(&a->db_ok)) {if(!db_save(a))rc=1;}
    db_close(a,rc?"failed":"stopped");
    json_object *s=app_snapshot(a,true);puts(json_object_to_json_string_ext(s,JSON_C_TO_STRING_PLAIN));json_object_put(s);
    pthread_mutex_destroy(&a->lock);pthread_mutex_destroy(&a->db_lock);free(a);return rc;
}
