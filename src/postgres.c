#include "perp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static int command(PGconn *p,const char *sql) {
    PGresult *r=PQexec(p,sql);int rc=PQresultStatus(r)==PGRES_COMMAND_OK?0:-1;PQclear(r);return rc;
}
static PGconn *connect_db(const char *url) {
    const char *keys[]={"dbname","connect_timeout","application_name",NULL};
    const char *values[]={url,"5","perplab-paper",NULL};return PQconnectdbParams(keys,values,1);
}
int pg_memory_open(Memory *m,const char *url,const char *source,const Config *c,Engine *e,char *err,size_t cap) {
    m->pg=connect_db(url);
    if(!m->pg||PQstatus(m->pg)!=CONNECTION_OK) {snprintf(err,cap,"PostgreSQL connection failed (check service and credentials)");goto fail;}
    PGresult *r=PQexec(m->pg,"SELECT pg_try_advisory_lock(791141926)");
    bool locked=PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r)==1&&!strcmp(PQgetvalue(r,0,0),"t");PQclear(r);
    if(!locked) {snprintf(err,cap,"another engine holds the PostgreSQL writer lock");goto fail;}
    if(command(m->pg,"CREATE TABLE IF NOT EXISTS runtime(id INTEGER PRIMARY KEY CHECK(id=1),updated_at TIMESTAMPTZ NOT NULL,payload JSONB NOT NULL)"))goto dbfail;
    if(command(m->pg,"SET statement_timeout='5s'; SET idle_in_transaction_session_timeout='10s'; CREATE TABLE IF NOT EXISTS identity(id INTEGER PRIMARY KEY CHECK(id=1),version INTEGER NOT NULL,symbol TEXT NOT NULL,source TEXT NOT NULL,initial_balance DOUBLE PRECISION NOT NULL); CREATE TABLE IF NOT EXISTS state(id INTEGER PRIMARY KEY CHECK(id=1),payload BYTEA NOT NULL); CREATE TABLE IF NOT EXISTS decisions(id BIGINT GENERATED ALWAYS AS IDENTITY PRIMARY KEY,time_ms BIGINT,reason TEXT,kind INTEGER,decision_ns BIGINT,equity DOUBLE PRECISION); CREATE TABLE IF NOT EXISTS fills(id BIGINT GENERATED ALWAYS AS IDENTITY PRIMARY KEY,time_ms BIGINT,kind TEXT,side INTEGER,skill TEXT,price DOUBLE PRECISION,qty DOUBLE PRECISION,fee DOUBLE PRECISION,net DOUBLE PRECISION,reason TEXT); CREATE TABLE IF NOT EXISTS account(id INTEGER PRIMARY KEY CHECK(id=1),updated_at TIMESTAMPTZ,market_time_ms BIGINT,balance DOUBLE PRECISION,equity DOUBLE PRECISION,side INTEGER,qty DOUBLE PRECISION,entries BIGINT,exits BIGINT,fees DOUBLE PRECISION,funding DOUBLE PRECISION,realized_net DOUBLE PRECISION,halted BOOLEAN);"))goto dbfail;
    if(command(m->pg,"ALTER TABLE fills ADD COLUMN IF NOT EXISTS entry_agent TEXT NOT NULL DEFAULT 'unknown'; ALTER TABLE fills ADD COLUMN IF NOT EXISTS decision_agent TEXT NOT NULL DEFAULT 'unknown'; ALTER TABLE fills ADD COLUMN IF NOT EXISTS ai_influence TEXT NOT NULL DEFAULT 'not_recorded'; UPDATE fills SET entry_agent=CASE WHEN skill='ai' THEN 'ai' WHEN skill IN ('pulse','recoil','explore') THEN 'deterministic' ELSE 'unknown' END WHERE entry_agent='unknown'; UPDATE fills SET decision_agent=CASE WHEN kind='open' THEN entry_agent WHEN kind='close' AND reason IN ('stop_loss','take_profit','time_exit','risk_limit') THEN 'deterministic' ELSE 'unknown' END WHERE decision_agent='unknown';"))goto dbfail;
    if(policy_schema(m->pg)||audit_schema(m->pg))goto dbfail;
    r=PQexec(m->pg,"SELECT version,symbol,source,initial_balance FROM identity WHERE id=1");
    if(PQresultStatus(r)!=PGRES_TUPLES_OK) {PQclear(r);goto dbfail;}
    if(PQntuples(r)) {
        bool match=atoi(PQgetvalue(r,0,0))==STATE_VERSION&&!strcmp(PQgetvalue(r,0,1),c->symbol)&&!strcmp(PQgetvalue(r,0,2),source)&&strtod(PQgetvalue(r,0,3),NULL)==c->initial_balance;
        PQclear(r);if(!match) {snprintf(err,cap,"PostgreSQL identity mismatch: use a separate database for a different market/source/balance");goto fail;}
    } else {
        PQclear(r);char version[16],balance[64];snprintf(version,sizeof(version),"%d",STATE_VERSION);snprintf(balance,sizeof(balance),"%.17g",c->initial_balance);
        const char *values[]={version,c->symbol,source,balance};r=PQexecParams(m->pg,"INSERT INTO identity VALUES(1,$1,$2,$3,$4)",4,NULL,values,NULL,NULL,0);
        bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);if(!ok)goto dbfail;
    }
    r=PQexecParams(m->pg,"SELECT payload FROM state WHERE id=1",0,NULL,NULL,NULL,NULL,1);
    if(PQresultStatus(r)!=PGRES_TUPLES_OK) {PQclear(r);goto dbfail;}
    if(PQntuples(r)) {
        if(PQgetlength(r,0,0)!=(int)sizeof(*e)) {PQclear(r);snprintf(err,cap,"saved state ABI differs; migrate or start a new database");goto fail;}
        memcpy(e,PQgetvalue(r,0,0),sizeof(*e));
        if(e->version!=STATE_VERSION||!isfinite(e->balance)||e->side<-1||e->side>1||e->entry_skill<0||e->entry_skill>=SKILLS) {PQclear(r);goto dbfail;}
    }
    PQclear(r);return 0;
dbfail:snprintf(err,cap,"PostgreSQL schema/state operation failed");
fail:if(m->pg)PQfinish(m->pg);m->pg=NULL;return -1;
}
static int params(PGconn *p,const char *sql,int n,const char *const *values) {
    PGresult *r=PQexecParams(p,sql,n,NULL,values,NULL,NULL,0);int rc=PQresultStatus(r)==PGRES_COMMAND_OK?0:-1;PQclear(r);return rc;
}
int pg_memory_save(Memory *m,const Engine *e,const Tick *t,const Event *v) {
    PGconn *p=m->pg;if(command(p,"BEGIN"))return -1;
    const char *state[]={(const char *)e};int lengths[]={sizeof(*e)},formats[]={1};Oid types[]={17};
    PGresult *r=PQexecParams(p,"INSERT INTO state VALUES(1,$1) ON CONFLICT(id) DO UPDATE SET payload=EXCLUDED.payload",1,types,state,lengths,formats,0);
    bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);if(!ok)goto rollback;
    char stamp[32],kind[16],side[16],ns[32],price[64],qty[64],fee[64],net[64],equity[64];
    snprintf(stamp,sizeof(stamp),"%llu",(unsigned long long)t->time_ms);snprintf(kind,sizeof(kind),"%d",v->kind);
    snprintf(side,sizeof(side),"%d",v->side);snprintf(ns,sizeof(ns),"%llu",(unsigned long long)v->decision_ns);
    snprintf(price,sizeof(price),"%.17g",v->price);snprintf(qty,sizeof(qty),"%.17g",v->qty);
    snprintf(fee,sizeof(fee),"%.17g",v->fee);snprintf(net,sizeof(net),"%.17g",v->net);
    snprintf(equity,sizeof(equity),"%.17g",engine_equity(e,e->last_mark));
    /* Store every fill/block and sample normal holds once per second. */
    if(v->kind||strcmp(v->reason,"hold")||e->ticks%100==0) {
        const char *values[]={stamp,v->reason,kind,ns,equity};
        if(params(p,"INSERT INTO decisions(time_ms,reason,kind,decision_ns,equity) VALUES($1,$2,$3,$4,$5)",5,values))goto rollback;
    }
    if(v->kind) {
        char version[32];snprintf(version,sizeof(version),"%lld",(long long)v->policy_version);
        const char *values[]={stamp,v->kind==1?"open":"close",side,skill_name(v->skill),price,qty,fee,net,v->reason,agent_name(v->entry_agent),agent_name(v->decision_agent),ai_influence_name(v->ai_influence),version};
        if(params(p,"INSERT INTO fills(time_ms,kind,side,skill,price,qty,fee,net,reason,entry_agent,decision_agent,ai_influence,policy_version) VALUES($1,$2,$3,$4,$5,$6,$7,$8,$9,$10,$11,$12,$13)",13,values))goto rollback;
    }
    if(v->audit&&audit_write_observation(p,v->audit_run,"production",v->policy_version,t->time_ms,v->audit))goto rollback;
    char balance[64],position[16],position_qty[64],entries[32],exits[32],fees[64],funding[64],realized[64];
    snprintf(balance,sizeof(balance),"%.17g",e->balance);snprintf(position,sizeof(position),"%d",e->side);snprintf(position_qty,sizeof(position_qty),"%.17g",e->qty);
    snprintf(entries,sizeof(entries),"%llu",(unsigned long long)e->entries);snprintf(exits,sizeof(exits),"%llu",(unsigned long long)e->exits);
    snprintf(fees,sizeof(fees),"%.17g",e->fees);snprintf(funding,sizeof(funding),"%.17g",e->funding);snprintf(realized,sizeof(realized),"%.17g",e->realized);
    const char *account[]={stamp,balance,equity,position,position_qty,entries,exits,fees,funding,realized,e->halted?"true":"false"};
    if(params(p,"INSERT INTO account VALUES(1,now(),$1,$2,$3,$4,$5,$6,$7,$8,$9,$10,$11) ON CONFLICT(id) DO UPDATE SET updated_at=EXCLUDED.updated_at,market_time_ms=EXCLUDED.market_time_ms,balance=EXCLUDED.balance,equity=EXCLUDED.equity,side=EXCLUDED.side,qty=EXCLUDED.qty,entries=EXCLUDED.entries,exits=EXCLUDED.exits,fees=EXCLUDED.fees,funding=EXCLUDED.funding,realized_net=EXCLUDED.realized_net,halted=EXCLUDED.halted",11,account))goto rollback;
    if(command(p,"COMMIT"))return -1;
    return 0;
rollback:command(p,"ROLLBACK");return -1;
}
int pg_memory_report(const char *url) {
    PGconn *p=connect_db(url);if(!p||PQstatus(p)!=CONNECTION_OK) {if(p)PQfinish(p);fprintf(stderr,"PostgreSQL unavailable\n");return -1;}
    const char *queries[]={"SELECT symbol,source,initial_balance FROM identity","SELECT * FROM account","SELECT kind,count(*),sum(fee) AS fees,sum(net) AS net_closed_pnl FROM fills GROUP BY kind","SELECT time_ms,kind,side,skill,price,qty,net,reason FROM fills ORDER BY id DESC LIMIT 10"};
    int rc=0;for(size_t q=0;q<sizeof(queries)/sizeof(queries[0]);q++) {
        PGresult *r=PQexec(p,queries[q]);if(PQresultStatus(r)!=PGRES_TUPLES_OK)rc=-1;
        else for(int row=0;row<PQntuples(r);row++) {for(int col=0;col<PQnfields(r);col++)printf("%s=%s%s",PQfname(r,col),PQgetvalue(r,row,col),col+1==PQnfields(r)?"\n":" ");}
        PQclear(r);
    }
    PQfinish(p);return rc;
}

int pg_telemetry_save(Memory *m,const Engine *e,const Config *c,const Knowledge *k,const Tick *t,const Event *v,AIWorker *ai,uint64_t durable_ns,const EngineLatency *latencies) {
    if(!m->pg)return 0;
    json_object *o=json_object_new_object();
#define NUM(key,value) json_object_object_add(o,key,json_object_new_double(value))
#define INT(key,value) json_object_object_add(o,key,json_object_new_int64((int64_t)(value)))
#define BOOL(key,value) json_object_object_add(o,key,json_object_new_boolean(value))
    INT("observed_ms",realtime_ms());INT("market_ms",e->last_ms);
    INT("ticks",e->ticks);INT("blocked",e->blocked);INT("opened_ms",e->opened_ms);
    INT("side",e->side);NUM("qty",e->qty);
    INT("decision_ns",v->decision_ns);NUM("durable_ms",(double)durable_ns/1e6);
    NUM("mark",e->last_mark);NUM("bid",t->bid);NUM("ask",t->ask);
    NUM("entry_price",e->entry_price);NUM("entry_fee",e->entry_fee);
    NUM("trade_funding",e->trade_funding);NUM("peak",e->peak);NUM("day_start_equity",e->day_start_equity);
    NUM("pulse",e->features.pulse);NUM("recoil",e->features.recoil);NUM("pressure",e->features.pressure);
    NUM("spread_bps",e->features.spread_bps);NUM("funding_hourly",e->last_funding);
    BOOL("deterministic",c->deterministic);BOOL("ai",c->ai);
    BOOL("pulse_enabled",c->pulse);BOOL("recoil_enabled",c->recoil);BOOL("explore_enabled",c->explore);
    NUM("order_usd",c->order_usd);NUM("leverage",c->leverage);
    NUM("initial_balance",c->initial_balance);NUM("risk_fraction",c->risk_fraction);NUM("fee_bps",c->fee_bps);NUM("slippage_bps",c->slippage_bps);NUM("max_depth_fraction",c->max_depth_fraction);
    INT("ai_interval_ms",c->ai_interval_ms);INT("ai_ttl_ms",c->ai_ttl_ms);INT("ai_timeout_ms",c->ai_timeout_ms);BOOL("ai_event_driven",c->ai_event_driven);
    NUM("max_drawdown",c->max_drawdown);NUM("daily_loss",c->daily_loss);
    NUM("stop_bps",c->stop_bps);NUM("take_bps",c->take_bps);NUM("max_spread_bps",c->max_spread_bps);
    INT("max_hold_ms",c->max_hold_ms);INT("stale_ms",c->stale_ms);
    json_object_object_add(o,"reason",json_object_new_string(v->reason));
    json_object_object_add(o,"entry_skill",json_object_new_string(e->side?skill_name(e->entry_skill):"none"));
    json_object_object_add(o,"entry_agent",json_object_new_string(e->side?agent_name(agent_for_skill(e->entry_skill)):"none"));
    json_object_object_add(o,"decision_agent",json_object_new_string(agent_name(v->decision_agent)));
    INT("event_kind",v->kind);
    INT("policy_version",v->policy_version);
    json_object_object_add(o,"effective_policy",policy_payload(c,k));
    json_object_object_add(o,"ai_model",json_object_new_string(c->ai_model));
    json_object *timings=json_object_new_object(),*ai_timings=NULL;
    json_object_object_add(timings,"started_ms",json_object_new_int64((int64_t)latencies->started_ms));
    for(int agent=AGENT_DETERMINISTIC;agent<=AGENT_AI;agent++) {
        json_object *row=json_object_new_object();
        json_object_object_add(row,"decision",agent==AGENT_DETERMINISTIC?latency_json(&latencies->decision):NULL);
        json_object_object_add(row,"execution",latency_json(&latencies->execution[agent]));
        json_object_object_add(row,"persistence",latency_json(&latencies->persistence[agent]));
        json_object_object_add(row,"trading",latency_json(&latencies->trading[agent]));
        json_object_object_add(timings,agent_name(agent),row);if(agent==AGENT_AI)ai_timings=row;
    }
    json_object_object_add(ai_timings,"signal_to_fill",latency_json(&latencies->ai_signal_trading));
    json_object_object_add(o,"agent_latency",timings);
    if(ai->started&&!pthread_mutex_trylock(&ai->mutex)) {
        json_object_object_add(ai_timings,"decision",latency_json(&ai->decision_latency));
        json_object_object_add(ai_timings,"worker_started_ms",json_object_new_int64((int64_t)ai->started_ms));
        INT("ai_requests",ai->requests);INT("ai_failures",ai->failures);
        BOOL("ai_request_pending",ai->in_flight);INT("ai_audit_dropped",ai->audit_dropped);
        BOOL("ai_advice_valid",ai->advice.valid);INT("ai_side",ai->advice.side);
        NUM("ai_confidence",ai->advice.confidence);INT("ai_expires_ms",ai->advice.expires_ms);
        pthread_mutex_unlock(&ai->mutex);
    }
    json_object *skills=json_object_new_array();
    for(int n=0;n<SKILLS;n++) {
        json_object *s=json_object_new_object();
        json_object_object_add(s,"name",json_object_new_string(skill_name(n)));
        json_object_object_add(s,"trades",json_object_new_int64((int64_t)e->skills[n].trades));
        json_object_object_add(s,"wins",json_object_new_int64((int64_t)e->skills[n].wins));
        json_object_object_add(s,"net",json_object_new_double(e->skills[n].net));
        json_object_array_add(skills,s);
    }
    json_object_object_add(o,"skills",skills);
    const char *values[]={json_object_to_json_string_ext(o,JSON_C_TO_STRING_PLAIN)};
    int rc=params(m->pg,"INSERT INTO runtime VALUES(1,now(),$1::jsonb) ON CONFLICT(id) DO UPDATE SET updated_at=EXCLUDED.updated_at,payload=EXCLUDED.payload",1,values);
    json_object_put(o);
#undef NUM
#undef INT
#undef BOOL
    return rc;
}
