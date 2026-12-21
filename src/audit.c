#include "perp.h"
#include <stdio.h>
#include <string.h>

int audit_schema(PGconn *pg) {
    PGresult *r=PQexec(pg,
        "CREATE TABLE IF NOT EXISTS opportunity_observations(id BIGSERIAL PRIMARY KEY,run_id TEXT NOT NULL,lane TEXT NOT NULL,policy_version BIGINT NOT NULL,time_ms BIGINT NOT NULL,payload JSONB NOT NULL);"
        "CREATE INDEX IF NOT EXISTS opportunity_time ON opportunity_observations(lane,time_ms DESC);"
        "CREATE INDEX IF NOT EXISTS opportunity_run ON opportunity_observations(run_id,lane);"
        "CREATE TABLE IF NOT EXISTS ai_request_audit(run_id TEXT NOT NULL,lane TEXT NOT NULL,request_id BIGINT NOT NULL,policy_version BIGINT NOT NULL,completed_ms BIGINT NOT NULL,payload JSONB NOT NULL,PRIMARY KEY(run_id,lane,request_id));"
        "CREATE INDEX IF NOT EXISTS request_audit_time ON ai_request_audit(lane,completed_ms DESC);"
        "CREATE TABLE IF NOT EXISTS schedule_experiments(id BIGSERIAL PRIMARY KEY,started_at TIMESTAMPTZ NOT NULL DEFAULT now(),updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),status TEXT NOT NULL,parent_policy BIGINT NOT NULL,policy JSONB NOT NULL,metadata JSONB NOT NULL,result JSONB);"
        "CREATE TABLE IF NOT EXISTS schedule_lanes(run_id BIGINT NOT NULL REFERENCES schedule_experiments(id),lane TEXT NOT NULL,summary JSONB NOT NULL,PRIMARY KEY(run_id,lane));"
        "CREATE TABLE IF NOT EXISTS schedule_fills(id BIGSERIAL PRIMARY KEY,run_id BIGINT NOT NULL REFERENCES schedule_experiments(id),lane TEXT NOT NULL,time_ms BIGINT NOT NULL,kind TEXT NOT NULL,side INTEGER NOT NULL,price DOUBLE PRECISION NOT NULL,qty DOUBLE PRECISION NOT NULL,fee DOUBLE PRECISION NOT NULL,net DOUBLE PRECISION NOT NULL,reason TEXT NOT NULL,entry_agent TEXT NOT NULL,decision_agent TEXT NOT NULL,request_id BIGINT NOT NULL);"
        "CREATE INDEX IF NOT EXISTS schedule_fills_run ON schedule_fills(run_id,lane,id);");
    bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);return ok?0:-1;
}
json_object *opportunity_payload(const Engine *before,const Engine *after,const Config *c,const Knowledge *k,const Instrument *i,const Tick *t,const Advice *a,const Event *v) {
    Engine preview=*before;preview.features=after->features;preview.started_ms=after->started_ms;
    int skill;double score,scale;int det=deterministic_signal(&preview,c,k,t,&skill,&score,&scale);
    const char *ai_state=!c->ai?"disabled":a->lookup_busy?"lookup_busy":!a->valid?(a->request_pending?"pending":"unavailable"):
        a->observed_ms>t->time_ms||a->observed_ms>t->received_ms?"future_input":
        a->expires_ms<t->received_ms||t->time_ms-a->observed_ms>(uint64_t)c->ai_ttl_ms?"expired":
        !a->side?"hold":a->confidence<c->ai_confidence_min?"low_confidence":"eligible";
    const char *gate=before->side?"position_open":v->kind==1?(v->decision_agent==AGENT_AI?"selected_ai":
        !strcmp(ai_state,"eligible")?(a->side==v->side?"ai_aligned":"deterministic_priority"):"selected_deterministic"):v->reason;
    json_object *o=json_object_new_object();
#define I(key,value) json_object_object_add(o,key,json_object_new_int64((int64_t)(value)))
#define N(key,value) json_object_object_add(o,key,json_object_new_double(value))
#define S(key,value) json_object_object_add(o,key,json_object_new_string(value))
    I("received_ms",t->received_ms);N("bid",t->bid);N("ask",t->ask);N("bid_size",t->bid_size);N("ask_size",t->ask_size);
    N("mark",t->mark);N("funding_hourly",t->funding_hourly);N("pulse",after->features.pulse);N("recoil",after->features.recoil);N("pressure",after->features.pressure);
    N("fast",after->features.fast);N("slow",after->features.slow);N("vol",after->features.vol);
    N("qty_step",i->qty_step);N("tick_size",i->tick_size);
    json_object_object_add(o,"suspended",json_object_new_boolean(t->suspended));
    json_object_object_add(o,"post_only",json_object_new_boolean(t->post_only));
    EntryQuality q=entry_quality(&after->features,c,i,t,det,skill);
    if(det) {
        N("det_movement_bps",q.movement_bps);N("det_roundtrip_bps",q.roundtrip_bps);N("det_required_bps",q.required_bps);
        N("det_cost_coverage",q.cost_coverage);N("det_price_confirmation_bps",q.price_confirmation_bps);N("det_book_support",q.book_support);
    }
    S("det_quality_reason",q.reason);
    json_object_object_add(o,"det_cost_passes",json_object_new_boolean(det&&q.passes));
    json_object_object_add(o,"det_cost_gate_enabled",json_object_new_boolean(c->deterministic_cost_gate));
    I("det_side",det);S("det_skill",skill_name(skill));I("position_before",before->side);I("position_after",after->side);
    I("ai_request_id",a->request_id);I("ai_input_ms",a->observed_ms);I("ai_started_ms",a->request_started_ms);I("ai_completed_ms",a->completed_ms);
    if(a->observed_ms&&t->received_ms>=a->observed_ms)I("ai_age_ms",t->received_ms-a->observed_ms);else json_object_object_add(o,"ai_age_ms",NULL);
    I("ai_side",a->side);N("ai_confidence",a->confidence);S("ai_state",ai_state);S("gate",gate);S("engine_reason",v->reason);
    I("event_kind",v->kind);S("decision_agent",agent_name(v->decision_agent));I("decision_ns",v->decision_ns);I("execution_ns",v->execution_ns);
    json_object_object_add(o,"ai_pending",json_object_new_boolean(a->request_pending));
#undef I
#undef N
#undef S
    return o;
}
int audit_write_observation(PGconn *pg,const char *run,const char *lane,int64_t policy,uint64_t ms,json_object *payload) {
    char version[32],stamp[32];snprintf(version,sizeof(version),"%lld",(long long)policy);snprintf(stamp,sizeof(stamp),"%llu",(unsigned long long)ms);
    const char *values[]={run,lane,version,stamp,json_object_to_json_string_ext(payload,JSON_C_TO_STRING_PLAIN)};
    PGresult *r=PQexecParams(pg,"INSERT INTO opportunity_observations(run_id,lane,policy_version,time_ms,payload) VALUES($1,$2,$3,$4,$5::jsonb)",5,NULL,values,NULL,NULL,0);
    bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);return ok?0:-1;
}
int audit_observation(PGconn *pg,const char *run,const char *lane,int64_t policy,const Engine *before,const Engine *after,const Config *c,const Knowledge *k,const Instrument *i,const Tick *t,const Advice *a,const Event *v) {
    json_object *o=opportunity_payload(before,after,c,k,i,t,a,v);int rc=audit_write_observation(pg,run,lane,policy,t->time_ms,o);json_object_put(o);return rc;
}
int audit_requests(PGconn *pg,const char *run,const char *lane,int64_t policy,AIWorker *ai) {
    AIRequestAudit records[AI_AUDIT_QUEUE];unsigned count=ai_audit_drain(ai,records,AI_AUDIT_QUEUE);
    for(unsigned n=0;n<count;n++) {
        AIRequestAudit *a=&records[n];json_object *o=json_object_new_object();
#define I(key,value) json_object_object_add(o,key,json_object_new_int64((int64_t)(value)))
#define N(key,value) json_object_object_add(o,key,json_object_new_double(value))
        I("input_ms",a->input_ms);I("started_ms",a->started_ms);I("completed_ms",a->completed_ms);
        N("duration_ms",a->duration_ms);N("queue_ms",a->queue_ms);N("pulse",a->pulse);N("recoil",a->recoil);N("pressure",a->pressure);
        I("side",a->side);N("confidence",a->confidence);I("input_tokens",a->input_tokens);I("cached_tokens",a->cached_tokens);I("output_tokens",a->output_tokens);
        json_object_object_add(o,"valid",json_object_new_boolean(a->valid));json_object_object_add(o,"usage_known",json_object_new_boolean(a->usage_known));
        json_object_object_add(o,"trigger",json_object_new_string(a->trigger==2?"signal_change":"interval"));
        json_object_object_add(o,"model",json_object_new_string(ai->config.ai_model));
        bool priced=(!strcmp(ai->config.ai_model,"gpt-4.1-mini")||!strcmp(ai->config.ai_model,"gpt-4.1-mini-2025-04-14"))&&!strcmp(ai->config.ai_url,"https://api.openai.com/v1/chat/completions")&&a->usage_known;
        if(priced)N("estimated_api_usd",((a->input_tokens-a->cached_tokens)*.4+a->cached_tokens*.1+a->output_tokens*1.6)/1e6);
        else json_object_object_add(o,"estimated_api_usd",NULL);
        json_object_object_add(o,"price_basis",json_object_new_string("OpenAI standard GPT-4.1 mini: input 0.40, cached 0.10, output 1.60 USD per million tokens; checked 2026-12-20; estimate, not invoice"));
#undef I
#undef N
        char version[32],id[32],stamp[32];snprintf(version,sizeof(version),"%lld",(long long)policy);snprintf(id,sizeof(id),"%llu",(unsigned long long)a->request_id);snprintf(stamp,sizeof(stamp),"%llu",(unsigned long long)a->completed_ms);
        const char *values[]={run,lane,id,version,stamp,json_object_to_json_string_ext(o,JSON_C_TO_STRING_PLAIN)};
        PGresult *r=PQexecParams(pg,"INSERT INTO ai_request_audit(run_id,lane,request_id,policy_version,completed_ms,payload) VALUES($1,$2,$3,$4,$5,$6::jsonb) ON CONFLICT DO NOTHING",6,NULL,values,NULL,NULL,0);
        bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);json_object_put(o);if(!ok)return -1;
    }
    return 0;
}
