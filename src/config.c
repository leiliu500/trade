#include "perp.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <limits.h>

uint64_t monotonic_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec*1000000000+(uint64_t)t.tv_nsec; }
uint64_t realtime_ms(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return (uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000; }
void sleep_ms(int ms) { struct timespec t = {ms/1000, (ms%1000)*1000000L}; nanosleep(&t, NULL); }
int read_text(const char *path, char *out, size_t cap) {
    FILE *f=fopen(path,"rb"); if (!f) return -1;
    size_t n=fread(out,1,cap-1,f); int extra=fgetc(f); int bad=ferror(f);
    fclose(f); out[n]=0; return bad || extra!=EOF ? -1 : (int)n;
}
json_object *json_parse_strict(const char *body) {
    json_tokener *p=json_tokener_new(); if (!p) return NULL;
    json_tokener_set_flags(p, JSON_TOKENER_STRICT);
    json_object *o=json_tokener_parse_ex(p,body,(int)strlen(body)+1);
    if(json_tokener_get_error(p)!=json_tokener_success) { if(o) json_object_put(o); o=NULL; }
    json_tokener_free(p); return o;
}
bool json_number(json_object *o, const char *key, double *out) {
    json_object *v=NULL;
    if (!json_object_object_get_ex(o,key,&v) ||
        !(json_object_is_type(v,json_type_double)||json_object_is_type(v,json_type_int))) return false;
    *out=json_object_get_double(v); return isfinite(*out);
}
void config_defaults(Config *c) {
    memset(c,0,sizeof(*c));
    strcpy(c->symbol,"PF_XBTUSD"); strcpy(c->db,"data/paper.db");
    strcpy(c->knowledge,"knowledge/policy.json"); strcpy(c->ai_skill,"skills/ai.md");
    strcpy(c->ai_url,"https://api.openai.com/v1/chat/completions");
    strcpy(c->ai_model,"gpt-4.1-mini"); strcpy(c->ai_key_env,"OPENAI_API_KEY");
    c->deterministic=true; c->pulse=true; c->recoil=true; c->explore=true;
    c->poll_ms=1000; c->stale_ms=3000; c->warmup=8; c->explore_ms=15000;
    c->cooldown_ms=5000; c->max_hold_ms=60000; c->ai_interval_ms=15000;
    c->ai_ttl_ms=30000; c->ai_timeout_ms=5000;
    c->initial_balance=10000; c->order_usd=100; c->leverage=2; c->risk_fraction=.002;
    c->max_spread_bps=8; c->stop_bps=25; c->take_bps=40; c->fee_bps=5;
    c->ai_confidence_min=.55;c->memory_weight=1;
    c->tool_market_features=c->tool_skill_memory=c->tool_costs=true;
    strcpy(c->ai_profile,"balanced");
    c->slippage_bps=1; c->max_drawdown=.05; c->daily_loss=.02; c->max_depth_fraction=.1;
}
int config_validate(const Config *c, char *error, size_t cap) {
#define REQUIRE(x,msg) do { if(!(x)) { snprintf(error,cap,"%s",msg); return -1; } } while(0)
    REQUIRE(!strncmp(c->symbol,"PF_",3),"only linear PF_ perpetual contracts are supported");
    for (const char *p=c->symbol; *p; ++p) REQUIRE((*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_',"invalid symbol");
    REQUIRE(c->poll_ms>=250 && c->poll_ms<=60000,"poll_ms must be 250..60000");
    REQUIRE(c->stale_ms>=100 && c->stale_ms<=60000,"stale_ms must be 100..60000");
    REQUIRE(c->warmup>=2&&c->warmup<=10000,"warmup must be 2..10000");
    REQUIRE(c->explore_ms>=1000&&c->cooldown_ms>=1000&&c->max_hold_ms>=1000,"trade intervals must be >=1000 ms");
    REQUIRE(c->initial_balance>0&&c->initial_balance<=1e9&&c->order_usd>0&&c->order_usd<=1e6,"invalid paper balance or order budget");
    REQUIRE(c->leverage>=1&&c->leverage<=5,"leverage must be 1..5");
    REQUIRE(c->risk_fraction>0&&c->risk_fraction<=.02,"risk_fraction must be (0,0.02]");
    REQUIRE(c->max_spread_bps>0&&c->max_spread_bps<=100,"invalid spread limit");
    REQUIRE(c->stop_bps>0&&c->stop_bps<=1000&&c->take_bps>0&&c->take_bps<=2000,"invalid exit thresholds");
    REQUIRE(c->fee_bps>=0&&c->fee_bps<=100&&c->slippage_bps>=0&&c->slippage_bps<=100,"invalid fee or slippage");
    REQUIRE(c->max_drawdown>0&&c->max_drawdown<=.5&&c->daily_loss>0&&c->daily_loss<=.5,"invalid loss limits");
    REQUIRE(c->max_depth_fraction>0&&c->max_depth_fraction<=1,"invalid depth fraction");
    REQUIRE(c->ai_interval_ms>=1000&&c->ai_ttl_ms>=1000&&c->ai_timeout_ms>=100&&c->ai_timeout_ms<=30000,"invalid AI intervals");
    REQUIRE(c->ai_ttl_ms<=300000,"AI ttl must be <=300000 ms");
    REQUIRE(c->db[0]&&c->knowledge[0],"empty database or knowledge path");
    REQUIRE(c->min_move_bps>=0&&c->min_move_bps<=30&&c->ai_confidence_min>=.55&&c->ai_confidence_min<=.95&&c->memory_weight>=0&&c->memory_weight<=1,"invalid adaptive policy bounds");
    REQUIRE(!strcmp(c->ai_profile,"balanced")||!strcmp(c->ai_profile,"cost_selective")||!strcmp(c->ai_profile,"trend_following")||!strcmp(c->ai_profile,"mean_reversion"),"invalid AI skill profile");
    REQUIRE(!c->ai||(!strncmp(c->ai_url,"https://",8)&&c->ai_model[0]&&c->ai_key_env[0]),"AI requires HTTPS URL, model and key environment variable");
    return 0;
#undef REQUIRE
}
int config_load(Config *c, const char *path, char *error, size_t cap) {
    char body[16384]; if(read_text(path,body,sizeof(body))<0) { snprintf(error,cap,"cannot read config: %s",path); return -1; }
    json_object *o=json_parse_strict(body);
    if(!o||!json_object_is_type(o,json_type_object)) { if(o)json_object_put(o); snprintf(error,cap,"invalid config JSON"); return -1; }
    int result=0;
    json_object_object_foreach(o,key,v) {
        bool matched=false;
#define STR(name) if(!strcmp(key,#name)) { matched=true; const char *s=json_object_get_string(v); if(!json_object_is_type(v,json_type_string)||!s||strlen(s)>=sizeof(c->name)) goto invalid; strcpy(c->name,s); }
#define BOOL(name) if(!strcmp(key,#name)) { matched=true; if(!json_object_is_type(v,json_type_boolean)) goto invalid; c->name=json_object_get_boolean(v); }
#define NUM(name) if(!strcmp(key,#name)) { matched=true; if(!json_number(o,key,&c->name)) goto invalid; }
#define INT(name) if(!strcmp(key,#name)) { matched=true; if(!json_object_is_type(v,json_type_int)||json_object_get_int64(v)<0||json_object_get_int64(v)>INT_MAX) goto invalid; c->name=json_object_get_int(v); }
        STR(symbol) STR(db) STR(knowledge) STR(ai_skill) STR(ai_url) STR(ai_model) STR(ai_key_env) STR(ai_profile)
        BOOL(deterministic) BOOL(ai) BOOL(pulse) BOOL(recoil) BOOL(explore)
        BOOL(ai_priority) BOOL(tool_market_features) BOOL(tool_skill_memory) BOOL(tool_costs) BOOL(ai_event_driven) BOOL(deterministic_cost_gate)
        INT(poll_ms) INT(stale_ms) INT(warmup) INT(explore_ms) INT(cooldown_ms) INT(max_hold_ms)
        INT(ai_interval_ms) INT(ai_ttl_ms) INT(ai_timeout_ms)
        NUM(initial_balance) NUM(order_usd) NUM(leverage) NUM(risk_fraction) NUM(max_spread_bps)
        NUM(stop_bps) NUM(take_bps) NUM(fee_bps) NUM(slippage_bps) NUM(max_drawdown) NUM(daily_loss) NUM(max_depth_fraction)
        NUM(min_move_bps) NUM(ai_confidence_min) NUM(memory_weight)
#undef STR
#undef BOOL
#undef NUM
#undef INT
        if(!matched) { snprintf(error,cap,"unknown config key: %s",key); result=-1; break; }
        continue;
invalid: snprintf(error,cap,"invalid value for: %s",key); result=-1; break;
    }
    json_object_put(o); return result ? result : config_validate(c,error,cap);
}
void knowledge_defaults(Knowledge *k) { *k=(Knowledge){.25,.65,2000,15000,10000,.65,.35,.25}; }
int knowledge_load(Knowledge *k, const char *path, char *error, size_t cap) {
    char b[4096]; if(read_text(path,b,sizeof(b))<0) {snprintf(error,cap,"cannot read knowledge: %s",path); return -1;}
    json_object *o=json_parse_strict(b); if(!o||!json_object_is_type(o,json_type_object)) {if(o)json_object_put(o); snprintf(error,cap,"invalid knowledge JSON");return -1;}
    int rc=0;
    json_object_object_foreach(o,key,value) {
        (void)value; bool matched=false;
#define K(name) if(!strcmp(key,#name)) {matched=true; if(!json_number(o,key,&k->name)) rc=-1;}
        K(pulse_threshold) K(recoil_threshold) K(fast_ms) K(slow_ms) K(vol_ms)
        K(pulse_momentum_weight) K(pulse_pressure_weight) K(explore_size)
#undef K
        if(!matched) rc=-1;
    }
    json_object_put(o);
    if(k->pulse_threshold<=0||k->pulse_threshold>1||k->recoil_threshold<=0||k->recoil_threshold>1||k->fast_ms<1||k->slow_ms<=k->fast_ms||k->vol_ms<1||k->explore_size<=0||k->explore_size>1||k->pulse_momentum_weight<0||k->pulse_pressure_weight<0||fabs(k->pulse_momentum_weight+k->pulse_pressure_weight-1)>1e-6) rc=-1;
    if(rc) snprintf(error,cap,"invalid knowledge fields or bounds");
    return rc;
}
