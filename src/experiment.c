#include "perp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <math.h>

static volatile sig_atomic_t stopped;
static void stop(int signal) {(void)signal;stopped=1;}
static int sql(PGconn *pg,const char *query) {
    PGresult *r=PQexec(pg,query);bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);return ok?0:-1;
}
static int parameters(PGconn *pg,const char *query,int count,const char **values) {
    PGresult *r=PQexecParams(pg,query,count,NULL,values,NULL,NULL,0);bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);return ok?0:-1;
}
typedef struct {
    const char *name;
    Config config;
    Engine engine;
    AIWorker ai;
    double notional,sum_bps,sum_bps2,max_drawdown;
    uint64_t ai_entries;
} Lane;
static json_object *lane_summary(Lane *lane) {
    Engine *e=&lane->engine;json_object *o=json_object_new_object();
#define I(key,value) json_object_object_add(o,key,json_object_new_int64((int64_t)(value)))
#define N(key,value) json_object_object_add(o,key,json_object_new_double(value))
    I("entries",e->entries);I("closed",e->exits);I("side",e->side);I("ai_entries",lane->ai_entries);
    N("realized_net",e->realized);N("fees",e->fees);N("funding",e->funding);N("balance",e->balance);N("equity",engine_equity(e,e->last_mark));
    N("notional",lane->notional);N("sum_trade_bps",lane->sum_bps);N("sum_trade_bps2",lane->sum_bps2);N("max_drawdown_usd",lane->max_drawdown);
    bool locked=lane->ai.started;if(locked)pthread_mutex_lock(&lane->ai.mutex);
    I("requests",lane->ai.requests);I("failures",lane->ai.failures);I("audit_dropped",lane->ai.audit_dropped);
    json_object_object_add(o,"decision_latency",latency_json(&lane->ai.decision_latency));
    if(locked)pthread_mutex_unlock(&lane->ai.mutex);
#undef I
#undef N
    return o;
}
static int save_lane(PGconn *pg,const char *id,Lane *lane) {
    json_object *o=lane_summary(lane);const char *values[]={id,lane->name,json_object_to_json_string_ext(o,JSON_C_TO_STRING_PLAIN)};
    int rc=parameters(pg,"INSERT INTO schedule_lanes(run_id,lane,summary) VALUES($1,$2,$3::jsonb) ON CONFLICT(run_id,lane) DO UPDATE SET summary=EXCLUDED.summary",3,values);json_object_put(o);return rc;
}
static int save_fill(PGconn *pg,const char *id,const char *lane,const Event *v,const Advice *a) {
    if(!v->kind)return 0;
    char ms[32],side[16],price[64],qty[64],fee[64],net[64],request[32];
    snprintf(ms,sizeof(ms),"%llu",(unsigned long long)v->time_ms);snprintf(side,sizeof(side),"%d",v->side);
    snprintf(price,sizeof(price),"%.17g",v->price);snprintf(qty,sizeof(qty),"%.17g",v->qty);snprintf(fee,sizeof(fee),"%.17g",v->fee);snprintf(net,sizeof(net),"%.17g",v->net);
    snprintf(request,sizeof(request),"%llu",(unsigned long long)(v->decision_agent==AGENT_AI?a->request_id:0));
    const char *values[]={id,lane,ms,v->kind==1?"open":"close",side,price,qty,fee,net,v->reason,agent_name(v->entry_agent),agent_name(v->decision_agent),request};
    return parameters(pg,"INSERT INTO schedule_fills(run_id,lane,time_ms,kind,side,price,qty,fee,net,reason,entry_agent,decision_agent,request_id) VALUES($1,$2,$3,$4,$5,$6,$7,$8,$9,$10,$11,$12,$13)",13,values);
}
static void idle_until_stop(void) {while(!stopped)sleep_ms(1000);}
int main(int argc,char **argv) {
    bool fresh=argc==2&&!strcmp(argv[1],"--new");
    if(argc>1&&!fresh) {fprintf(stderr,"Usage: schedule-test [--new]\n");return 1;}
    signal(SIGINT,stop);signal(SIGTERM,stop);setvbuf(stdout,NULL,_IOLBF,0);
    const char *url=getenv("PERPLAB_DATABASE_URL");if(!url) {fprintf(stderr,"Experiment database is not configured\n");return 1;}
    PGconn *pg=PQconnectdb(url);if(PQstatus(pg)!=CONNECTION_OK) {PQfinish(pg);return 1;}
    PGresult *r=PQexec(pg,"SELECT pg_try_advisory_lock(791141927)");bool locked=PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r)&&!strcmp(PQgetvalue(r,0,0),"t");PQclear(r);
    if(!locked||sql(pg,"SET statement_timeout='5s'")) {PQfinish(pg);return 1;}
    r=PQexec(pg,"SELECT id,status FROM schedule_experiments ORDER BY id DESC LIMIT 1");
    if(PQresultStatus(r)!=PGRES_TUPLES_OK) {PQclear(r);PQfinish(pg);return 1;}
    if(PQntuples(r)&&!fresh) {
        PQclear(r);sql(pg,"UPDATE schedule_experiments SET status='interrupted',updated_at=now() WHERE status IN ('running','draining')");
        puts("Existing experiment retained. Stop this service and use --new to explicitly start another paired trial.");idle_until_stop();PQfinish(pg);return 0;
    }
    PQclear(r);
    Config c;Knowledge k;config_defaults(&c);knowledge_defaults(&k);char err[512];
    if(config_load(&c,"config/paper.json",err,sizeof(err))||knowledge_load(&k,c.knowledge,err,sizeof(err))) {PQfinish(pg);return 1;}
    r=PQexec(pg,"SELECT payload FROM runtime WHERE id=1");
    json_object *runtime=NULL,*policy=NULL,*version=NULL;
    if(PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r))runtime=json_parse_strict(PQgetvalue(r,0,0));
    PQclear(r);
    if(!runtime||!json_object_object_get_ex(runtime,"effective_policy",&policy)||!json_object_object_get_ex(runtime,"policy_version",&version)||
       policy_validate(json_object_to_json_string_ext(policy,JSON_C_TO_STRING_PLAIN),&c,&k,&c,&k,err,sizeof(err))||!c.ai) {
        if(runtime)json_object_put(runtime);
        PQfinish(pg);fprintf(stderr,"Waiting for an AI-enabled effective paper policy\n");return 1;
    }
    int64_t parent=json_object_get_int64(version);char parent_text[32];snprintf(parent_text,sizeof(parent_text),"%lld",(long long)parent);
    /* The two lanes start flat with identical balances and skill memory. */
    Lane lanes[2]={{.name="baseline",.config=c},{.name="event",.config=c}};
    lanes[0].config.ai_event_driven=false;lanes[1].config.ai_event_driven=true;
    lanes[0].config.ai_interval_ms=lanes[1].config.ai_interval_ms=15000;
    if(curl_global_init(CURL_GLOBAL_DEFAULT)) {json_object_put(runtime);PQfinish(pg);return 1;}
    Market market={0};Instrument instrument;Tick reference;Stream *stream=NULL;int status=1;char run[64]={0},id[32]={0};
    if(market_init(&market)||market_instrument(&market,c.symbol,&instrument,err,sizeof(err))||market_tick(&market,c.symbol,&reference,err,sizeof(err)))goto done;
    stream=stream_start(c.symbol,&reference);if(!stream)goto done;
    for(unsigned n=0;n<2;n++) {engine_init(&lanes[n].engine,&lanes[n].config);if(ai_start(&lanes[n].ai,&lanes[n].config,err,sizeof(err)))goto done;}
    json_object *metadata=json_object_new_object();
#define N(key,value) json_object_object_add(metadata,key,json_object_new_double(value))
    N("order_usd",c.order_usd);N("leverage",c.leverage);N("stop_bps",c.stop_bps);N("take_bps",c.take_bps);N("fee_bps",c.fee_bps);N("slippage_bps",c.slippage_bps);
    N("max_drawdown",c.max_drawdown);N("daily_loss",c.daily_loss);N("initial_balance",c.initial_balance);N("risk_fraction",c.risk_fraction);N("max_depth_fraction",c.max_depth_fraction);N("qty_step",instrument.qty_step);N("tick_size",instrument.tick_size);
    N("ai_interval_ms",15000);N("ai_ttl_ms",c.ai_ttl_ms);N("ai_timeout_ms",c.ai_timeout_ms);N("max_spread_bps",c.max_spread_bps);
    N("duration_limit_seconds",7200);N("target_closed_per_lane",30);N("loss_budget_per_lane_usd",5);N("combined_api_budget_usd",2);N("combined_request_budget",1000);
#undef N
    json_object_object_add(metadata,"symbol",json_object_new_string(c.symbol));json_object_object_add(metadata,"model",json_object_new_string(c.ai_model));
    json_object_object_add(metadata,"comparison",json_object_new_string("Same quotes, fixed policy, independent flat paper accounts and empty skill memory; baseline 15s versus event-triggered minimum 5s and maximum 8 requests/60s. Stochastic model responses prevent a pure latency-only causal claim."));
    const char *create[]={parent_text,json_object_to_json_string_ext(policy,JSON_C_TO_STRING_PLAIN),json_object_to_json_string_ext(metadata,JSON_C_TO_STRING_PLAIN)};
    r=PQexecParams(pg,"INSERT INTO schedule_experiments(status,parent_policy,policy,metadata) VALUES('running',$1,$2::jsonb,$3::jsonb) RETURNING id",3,NULL,create,NULL,NULL,0);json_object_put(metadata);
    if(PQresultStatus(r)!=PGRES_TUPLES_OK||!PQntuples(r)) {PQclear(r);goto done;}
    snprintf(id,sizeof(id),"%s",PQgetvalue(r,0,0));snprintf(run,sizeof(run),"experiment-%s",id);PQclear(r);
    printf("Paired paper schedule experiment %s started; production account is separate\n",id);
    uint64_t started=monotonic_ns(),last_quote=started,last_cost=0;bool draining=false;const char *finish_reason="time_limit";
    status=0;
    while(!stopped) {
        Tick tick;if(!stream_next(stream,&tick)) {if(monotonic_ns()-last_quote>UINT64_C(90000000000)) {status=1;break;}continue;}
        last_quote=monotonic_ns();
        if(!tick_valid(&tick,&c,lanes[0].engine.last_ms))continue;
        if(last_quote-started>=UINT64_C(7200000000000))draining=true;
        if(lanes[0].engine.exits>=30&&lanes[1].engine.exits>=30) {draining=true;finish_reason="sample_target";}
        for(unsigned n=0;n<2;n++)if(lanes[n].engine.balance+lanes[n].engine.side*lanes[n].engine.qty*(tick.mark-lanes[n].engine.entry_price)-c.initial_balance<=-5) {draining=true;finish_reason="loss_budget";}
        if(last_quote-last_cost>UINT64_C(10000000000)) {
            uint64_t requests=0,failures=0;
            for(unsigned n=0;n<2;n++) {pthread_mutex_lock(&lanes[n].ai.mutex);requests+=lanes[n].ai.requests;failures+=lanes[n].ai.failures;pthread_mutex_unlock(&lanes[n].ai.mutex);}
            if(requests>=1000) {draining=true;finish_reason="request_budget";}
            if(failures>=3) {draining=true;finish_reason="api_failures";}
            const char *cost[]={run};r=PQexecParams(pg,"SELECT coalesce(sum((payload->>'estimated_api_usd')::double precision),0) FROM ai_request_audit WHERE run_id=$1",1,NULL,cost,NULL,NULL,0);
            if(PQresultStatus(r)!=PGRES_TUPLES_OK) {PQclear(r);status=1;break;}
            if(strtod(PQgetvalue(r,0,0),NULL)>=2) {draining=true;finish_reason="api_budget";}PQclear(r);last_cost=last_quote;
        }
        if(sql(pg,"BEGIN")) {status=1;break;}
        for(unsigned n=0;n<2;n++) {
            Lane *lane=&lanes[n];Engine before=lane->engine;Advice advice=ai_latest(&lane->ai);Config effective=lane->config;
            if(draining)effective.deterministic=effective.ai=false;
            uint64_t start=monotonic_ns();Event event=engine_step(&lane->engine,&effective,&k,&instrument,&tick,&advice);event.decision_ns=monotonic_ns()-start;
            if(event.kind==1&&event.entry_agent==AGENT_AI)lane->ai_entries++;
            if(event.kind==2) {double notional=before.qty*before.entry_price,bps=event.net/notional*10000;lane->notional+=notional;lane->sum_bps+=bps;lane->sum_bps2+=bps*bps;}
            double drawdown=lane->engine.peak-engine_equity(&lane->engine,tick.mark);lane->max_drawdown=fmax(lane->max_drawdown,drawdown);
            if(audit_observation(pg,run,lane->name,parent,&before,&lane->engine,&effective,&k,&instrument,&tick,&advice,&event)||save_fill(pg,id,lane->name,&event,&advice)||
               audit_requests(pg,run,lane->name,parent,&lane->ai)||save_lane(pg,id,lane)) {status=1;break;}
        }
        const char *update[]={id,draining?"draining":"running"};
        if(status||parameters(pg,"UPDATE schedule_experiments SET updated_at=now(),status=$2 WHERE id=$1",2,update)||sql(pg,"COMMIT")) {sql(pg,"ROLLBACK");status=1;break;}
        if(draining&&lanes[0].engine.side==0&&lanes[1].engine.side==0)break;
        if(!draining)for(unsigned n=0;n<2;n++)ai_submit(&lanes[n].ai,&lanes[n].engine,&tick);
    }
    for(unsigned n=0;n<2;n++) {
        ai_stop(&lanes[n].ai);
        if(audit_requests(pg,run,lanes[n].name,parent,&lanes[n].ai)||save_lane(pg,id,&lanes[n]))status=1;
    }
    if(id[0]) {
        const char *finish[]={id,stopped||status?"interrupted":"completed",finish_reason};
        if(parameters(pg,"UPDATE schedule_experiments SET status=$2,updated_at=now(),result=jsonb_build_object('finish_reason',$3::text) WHERE id=$1",3,finish))status=1;
    }
done:
    stream_stop(stream);for(unsigned n=0;n<2;n++)ai_stop(&lanes[n].ai);
    market_destroy(&market);curl_global_cleanup();json_object_put(runtime);
    if(!status&&!stopped) {puts("Schedule experiment completed; results retained. No automatic repeated API trials.");idle_until_stop();}
    PQfinish(pg);return status;
}
