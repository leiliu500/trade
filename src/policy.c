#include "perp.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>

json_object *policy_payload(const Config *c,const Knowledge *k) {
    json_object *root=json_object_new_object(),*cfg=json_object_new_object(),*knowledge=json_object_new_object();
#define B(name) json_object_object_add(cfg,#name,json_object_new_boolean(c->name))
#define I(name) json_object_object_add(cfg,#name,json_object_new_int(c->name))
#define N(name) json_object_object_add(cfg,#name,json_object_new_double(c->name))
    B(deterministic);B(ai);B(pulse);B(recoil);B(explore);B(ai_priority);B(tool_market_features);B(tool_skill_memory);B(tool_costs);B(ai_event_driven);B(deterministic_cost_gate);
    I(explore_ms);I(cooldown_ms);I(max_hold_ms);N(min_move_bps);N(ai_confidence_min);N(memory_weight);
    json_object_object_add(cfg,"ai_profile",json_object_new_string(c->ai_profile));
#undef B
#undef I
#undef N
#define K(name) json_object_object_add(knowledge,#name,json_object_new_double(k->name))
    K(pulse_threshold);K(recoil_threshold);K(fast_ms);K(slow_ms);K(vol_ms);K(pulse_momentum_weight);K(pulse_pressure_weight);K(explore_size);
#undef K
    json_object_object_add(root,"config",cfg);json_object_object_add(root,"knowledge",knowledge);
    json_object_object_add(root,"lesson",json_object_new_string(c->supervisor_lesson));return root;
}
int policy_validate(const char *body,const Config *base,const Knowledge *base_k,Config *out,Knowledge *out_k,char *error,size_t cap) {
    json_object *root=json_parse_strict(body),*cfg=NULL,*k=NULL,*lesson=NULL;int rc=-1;Config candidate=*base;Knowledge knowledge=*base_k;
    if(!root||!json_object_is_type(root,json_type_object)||json_object_object_length(root)!=3||
       !json_object_object_get_ex(root,"config",&cfg)||!json_object_is_type(cfg,json_type_object)||
       !json_object_object_get_ex(root,"knowledge",&k)||!json_object_is_type(k,json_type_object)||json_object_object_length(k)!=8||
       !json_object_object_get_ex(root,"lesson",&lesson)||!json_object_is_type(lesson,json_type_string)||json_object_get_string_len(lesson)>800||
       (size_t)json_object_get_string_len(lesson)!=strlen(json_object_get_string(lesson)))goto done;
    json_object *optional=NULL;
    int expected=16+json_object_object_get_ex(cfg,"ai_event_driven",&optional)+json_object_object_get_ex(cfg,"deterministic_cost_gate",&optional);
    if(json_object_object_length(cfg)!=expected)goto done;
    candidate.ai_event_driven=false; /* Legacy policy versions use the original interval. */
    candidate.deterministic_cost_gate=false; /* Legacy policies must remain reproducible. */
    json_object_object_foreach(cfg,key,v) {
        bool matched=false;
#define B(name) if(!strcmp(key,#name)) {matched=true;if(!json_object_is_type(v,json_type_boolean))goto done;candidate.name=json_object_get_boolean(v);}
#define I(name) if(!strcmp(key,#name)) {matched=true;if(!json_object_is_type(v,json_type_int)||json_object_get_int64(v)<0||json_object_get_int64(v)>600000)goto done;candidate.name=json_object_get_int(v);}
#define N(name) if(!strcmp(key,#name)) {matched=true;if(!json_number(cfg,key,&candidate.name))goto done;}
        B(deterministic) B(ai) B(pulse) B(recoil) B(explore) B(ai_priority) B(tool_market_features) B(tool_skill_memory) B(tool_costs) B(ai_event_driven) B(deterministic_cost_gate)
        I(explore_ms) I(cooldown_ms) I(max_hold_ms) N(min_move_bps) N(ai_confidence_min) N(memory_weight)
        if(!strcmp(key,"ai_profile")) {
            matched=true;if(!json_object_is_type(v,json_type_string))goto done;
            const char *s=json_object_get_string(v);
            if(strcmp(s,"balanced")&&strcmp(s,"cost_selective")&&strcmp(s,"trend_following")&&strcmp(s,"mean_reversion"))goto done;
            snprintf(candidate.ai_profile,sizeof(candidate.ai_profile),"%s",s);
        }
        if(!matched)goto done;
#undef B
#undef I
#undef N
    }
    json_object_object_foreach(k,key2,v2) {
        (void)v2;bool matched=false;
#define K(name) if(!strcmp(key2,#name)) {matched=true;if(!json_number(k,key2,&knowledge.name))goto done;}
        K(pulse_threshold) K(recoil_threshold) K(fast_ms) K(slow_ms) K(vol_ms) K(pulse_momentum_weight) K(pulse_pressure_weight) K(explore_size)
#undef K
        if(!matched)goto done;
    }
    if((!candidate.deterministic&&!candidate.ai)||(!candidate.ai&&!(candidate.deterministic&&(candidate.pulse||candidate.recoil||candidate.explore)))||!candidate.tool_costs||
       candidate.explore_ms<15000||candidate.explore_ms>300000||candidate.cooldown_ms<1000||candidate.cooldown_ms>120000||candidate.max_hold_ms<30000||candidate.max_hold_ms>600000||
       knowledge.pulse_threshold<.1||knowledge.pulse_threshold>.95||knowledge.recoil_threshold<.1||knowledge.recoil_threshold>.95||
       knowledge.fast_ms<500||knowledge.fast_ms>10000||knowledge.slow_ms<2*knowledge.fast_ms||knowledge.slow_ms>120000||knowledge.vol_ms<1000||knowledge.vol_ms>60000||
       knowledge.pulse_momentum_weight<0||knowledge.pulse_pressure_weight<0||fabs(knowledge.pulse_momentum_weight+knowledge.pulse_pressure_weight-1)>1e-6||knowledge.explore_size<.05||knowledge.explore_size>.25||
       config_validate(&candidate,error,cap))goto done;
    snprintf(candidate.supervisor_lesson,sizeof(candidate.supervisor_lesson),"%s",json_object_get_string(lesson));
    snprintf(candidate.policy_knowledge,sizeof(candidate.policy_knowledge),"%s",json_object_to_json_string_ext(k,JSON_C_TO_STRING_PLAIN));
    *out=candidate;*out_k=knowledge;rc=0;
done:if(root)json_object_put(root);if(rc)snprintf(error,cap,"policy rejected: schema, allowed fields, or bounds violated");return rc;
}
int policy_schema(PGconn *pg) {
    const char *sql="CREATE TABLE IF NOT EXISTS policy_versions(id BIGSERIAL PRIMARY KEY,created_at TIMESTAMPTZ NOT NULL DEFAULT now(),parent_id BIGINT NOT NULL,status TEXT NOT NULL,payload JSONB NOT NULL,summary TEXT NOT NULL);"
      "INSERT INTO policy_versions(id,parent_id,status,payload,summary) VALUES(0,0,'baseline','{}','Original paper policy') ON CONFLICT(id) DO NOTHING;"
      "CREATE TABLE IF NOT EXISTS policy_control(id INTEGER PRIMARY KEY CHECK(id=1),version BIGINT NOT NULL REFERENCES policy_versions(id),updated_at TIMESTAMPTZ NOT NULL DEFAULT now());"
      "INSERT INTO policy_control(id,version) VALUES(1,0) ON CONFLICT(id) DO NOTHING;"
      "CREATE TABLE IF NOT EXISTS policy_applications(version BIGINT PRIMARY KEY REFERENCES policy_versions(id),applied_at TIMESTAMPTZ NOT NULL DEFAULT now(),status TEXT NOT NULL,message TEXT NOT NULL);"
      "CREATE TABLE IF NOT EXISTS supervisor_reviews(id BIGSERIAL PRIMARY KEY,created_at TIMESTAMPTZ NOT NULL DEFAULT now(),status TEXT NOT NULL,summary TEXT NOT NULL,metrics JSONB NOT NULL,proposal JSONB,policy_version BIGINT,evaluation JSONB);"
      "CREATE TABLE IF NOT EXISTS supervisor_memory(id BIGSERIAL PRIMARY KEY,created_at TIMESTAMPTZ NOT NULL DEFAULT now(),review_id BIGINT REFERENCES supervisor_reviews(id),lesson TEXT NOT NULL,evidence JSONB NOT NULL);"
      "CREATE TABLE IF NOT EXISTS supervisor_state(id INTEGER PRIMARY KEY CHECK(id=1),updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),payload JSONB NOT NULL);"
      "ALTER TABLE fills ADD COLUMN IF NOT EXISTS policy_version BIGINT NOT NULL DEFAULT 0;";
    PGresult *r=PQexec(pg,sql);bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);return ok?0:-1;
}
int policy_store_baseline(Memory *m,const Config *c,const Knowledge *k) {
    json_object *payload=policy_payload(c,k);const char *values[]={json_object_to_json_string_ext(payload,JSON_C_TO_STRING_PLAIN)};
    PGresult *r=PQexecParams(m->pg,"UPDATE policy_versions SET payload=$1::jsonb WHERE id=0 AND payload='{}'::jsonb",1,NULL,values,NULL,NULL,0);
    bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);json_object_put(payload);return ok?0:-1;
}
int policy_read(Memory *m,bool restore,int64_t current,int64_t *version,char *body,size_t cap) {
    if(!m->pg)return 0;
    const char *query=restore?
        "SELECT v.id,v.payload FROM policy_applications a JOIN policy_versions v ON v.id=a.version WHERE a.status='applied' ORDER BY a.applied_at DESC,a.version DESC LIMIT 1":
        "SELECT v.id,v.payload FROM policy_control c JOIN policy_versions v ON v.id=c.version LEFT JOIN policy_applications a ON a.version=v.id WHERE c.id=1 AND (a.status IS NULL OR a.status<>'rejected')";
    PGresult *r=PQexec(m->pg,query);int result=-1;
    if(PQresultStatus(r)!=PGRES_TUPLES_OK)goto done;
    result=0;if(!PQntuples(r))goto done;
    int64_t id=strtoll(PQgetvalue(r,0,0),NULL,10);if(id==current||id==0)goto done;
    const char *value=PQgetvalue(r,0,1);if(strlen(value)>=cap) {result=-1;goto done;}
    strcpy(body,value);*version=id;result=1;
done:PQclear(r);return result;
}
int policy_ack(Memory *m,int64_t version,const char *status,const char *message) {
    char id[32];snprintf(id,sizeof(id),"%lld",(long long)version);const char *values[]={id,status,message};
    PGresult *r=PQexecParams(m->pg,"INSERT INTO policy_applications(version,status,message) VALUES($1,$2,$3) ON CONFLICT(version) DO UPDATE SET status=EXCLUDED.status,message=EXCLUDED.message,applied_at=now()",3,NULL,values,NULL,NULL,0);
    bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);return ok?0:-1;
}
int policy_supervised_ready(Memory *m,int64_t version) {
    char id[32];snprintf(id,sizeof(id),"%lld",(long long)version);const char *values[]={id};
    PGresult *r=PQexecParams(m->pg,
        "SELECT status NOT IN ('trial','rollback_pending') OR EXISTS(SELECT FROM supervisor_state WHERE id=1 AND updated_at>now()-interval '120 seconds' AND payload->>'status' NOT IN ('audit_failed','rollback_rejected')) FROM policy_versions WHERE id=$1",
        1,NULL,values,NULL,NULL,0);
    int result=-1;
    if(PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r)==1)result=!strcmp(PQgetvalue(r,0,0),"t");
    PQclear(r);return result;
}
