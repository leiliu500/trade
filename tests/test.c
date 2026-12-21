#include "perp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>

static unsigned assertions;
#define CHECK(x) do { assertions++; if(!(x)) {fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);exit(1);} } while(0)
#define NEAR(a,b,tol) CHECK(fabs((a)-(b))<(tol))
static Config c;
static Knowledge k;
static Instrument instrument={.qty_step=.0001,.tick_size=1,.contract_size=1};
static Tick tick(uint64_t n,double mid) {
    uint64_t ms=UINT64_C(1800000000000)+n*1000;
    return (Tick){.time_ms=ms,.received_ms=ms,.bid=mid-.5,.ask=mid+.5,.bid_size=1,.ask_size=1,.mark=mid,.funding_hourly=.00001};
}
static void setup(void) {config_defaults(&c);knowledge_defaults(&k);c.warmup=2;c.explore_ms=1000;c.cooldown_ms=1000;c.max_hold_ms=2000;}
static Event step(Engine *e,Tick t,Advice *a) {return engine_step(e,&c,&k,&instrument,&t,a);}
static Engine opened(void) {
    Engine e;engine_init(&e,&c);Tick t=tick(0,50000);CHECK(step(&e,t,NULL).kind==0);
    t=tick(1,50000);CHECK(step(&e,t,NULL).kind==1);CHECK(e.side==1);return e;
}
static void test_entries(void) {
    setup();Engine e;engine_init(&e,&c);bool long_seen=false,short_seen=false;
    for(unsigned n=0;n<30;n++) {Event v=step(&e,tick(n,50000),NULL);if(v.kind==1) {long_seen|=v.side==1;short_seen|=v.side==-1;CHECK(v.skill==EXPLORE);CHECK(v.qty>0);CHECK(v.qty*v.price<=c.order_usd);}}
    CHECK(e.entries>0);CHECK(e.exits>0);CHECK(long_seen&&short_seen);
    c.deterministic=false;c.ai=false;engine_init(&e,&c);
    for(unsigned n=0;n<30;n++)CHECK(step(&e,tick(n,50000+100*n),NULL).kind==0);
    CHECK(e.entries==0);
    setup();c.explore=false;c.pulse=false;c.recoil=false;engine_init(&e,&c);
    for(unsigned n=0;n<30;n++)CHECK(step(&e,tick(n,50000),NULL).kind==0);
    CHECK(e.entries==0);
}
static void test_accounting(void) {
    setup();Engine e=opened();double entry=e.entry_price,qty=e.qty,fee=e.entry_fee;
    CHECK(entry>50000.5);NEAR(c.initial_balance-e.balance,fee,1e-9);
    c.deterministic=false;c.ai=false;
    Tick t=tick(3,50100);Event v=step(&e,t,NULL);CHECK(v.kind==2);CHECK(e.side==0);CHECK(v.side==-1);
    double funding=qty*50000*.00001*2000/3600000;
    NEAR(v.net,qty*(v.price-entry)-fee-v.fee-funding,1e-9);
    NEAR(e.balance,c.initial_balance+v.net,1e-9);NEAR(e.realized,v.net,1e-9);NEAR(e.funding,funding,1e-12);
    CHECK(e.skills[EXPLORE].trades==1);CHECK(e.skills[EXPLORE].wins==1);
    setup();engine_init(&e,&c);for(unsigned n=0;n<=4;n++)step(&e,tick(n,50000),NULL);
    CHECK(e.side==-1);double start=e.balance;
    t=tick(5,49900);step(&e,t,NULL);CHECK(e.balance>start); /* Positive funding pays shorts. */
    Event close=step(&e,tick(6,49900),NULL);CHECK(close.kind==2);CHECK(close.side==1);
    NEAR(e.balance,c.initial_balance+e.realized,1e-8);
}
static void test_bad_ticks(void) {
    setup();Engine e;engine_init(&e,&c);Tick t=tick(0,50000);
    t.bid=NAN;CHECK(!tick_valid(&t,&c,0));CHECK(step(&e,t,NULL).kind==0);CHECK(e.ticks==0);
    t=tick(0,50000);t.ask=t.bid-1;CHECK(!tick_valid(&t,&c,0));
    t=tick(0,50000);t.received_ms+=10000;CHECK(!tick_valid(&t,&c,0));
    t=tick(0,50000);t.time_ms+=10000;CHECK(!tick_valid(&t,&c,0));
    t=tick(0,50000);t.ask_size=0;CHECK(!tick_valid(&t,&c,0));
    t=tick(0,50000);t.funding_hourly=INFINITY;CHECK(!tick_valid(&t,&c,0));
    t=tick(0,50000);step(&e,t,NULL);CHECK(step(&e,t,NULL).kind==0);CHECK(e.ticks==1);
    t=tick(1,50000);t.suspended=true;CHECK(step(&e,t,NULL).kind==0);CHECK(e.entries==0);
    t=tick(2,50000);t.post_only=true;CHECK(step(&e,t,NULL).kind==0);
    t=tick(3,50000);t.ask+=100;CHECK(!strcmp(step(&e,t,NULL).reason,"spread_limit"));
    t=tick(4,50000);t.ask_size=.0000001;CHECK(!strcmp(step(&e,t,NULL).reason,"size_or_margin_limit"));
}
static void test_exits(void) {
    setup();Engine e=opened();Tick t=tick(2,49000);Event v=step(&e,t,NULL);CHECK(v.kind==2);CHECK(!strcmp(v.reason,"stop_loss"));CHECK(v.net<0);
    setup();e=opened();t=tick(2,51000);v=step(&e,t,NULL);CHECK(v.kind==2);CHECK(!strcmp(v.reason,"take_profit"));CHECK(v.net>0);
    setup();e=opened();t=tick(2,50000);t.ask=60000;c.deterministic=false;
    t.time_ms+=1000;t.received_ms=t.time_ms;v=step(&e,t,NULL);CHECK(v.kind==2); /* Wide spread cannot veto closing. */
    setup();e=opened();e.peak=e.balance*2;v=step(&e,tick(2,50000),NULL);CHECK(v.kind==2);CHECK(e.halted);CHECK(!strcmp(v.reason,"risk_limit"));
    CHECK(step(&e,tick(10,50000),NULL).kind==0);
    setup();e=opened();e.day_start_equity=e.balance*2;v=step(&e,tick(2,50000),NULL);CHECK(v.kind==2);CHECK(!strcmp(v.reason,"risk_limit"));
    CHECK(step(&e,tick(10,50000),NULL).kind==0);
    Tick tomorrow=tick(86400,50000);step(&e,tomorrow,NULL);CHECK(e.entries==2);
}
static void test_ai(void) {
    setup();Advice a;
    CHECK(advice_parse("{\"side\":\"long\",\"confidence\":0.8}",1800000000000,30000,&a));
    CHECK(a.side==1&&a.valid);NEAR(a.confidence,.8,1e-12);
    CHECK(!advice_parse("{\"side\":\"buy\",\"confidence\":0.8}",0,30000,&a));
    CHECK(!advice_parse("{\"side\":\"long\",\"confidence\":1.8}",0,30000,&a));
    CHECK(!advice_parse("{\"side\":\"long\",\"confidence\":\"0.8\"}",0,30000,&a));
    CHECK(!advice_parse("{\"side\":\"long\",\"confidence\":NaN}",0,30000,&a));
    CHECK(!advice_parse("{\"side\":\"long\",\"confidence\":0.8,\"size\":10000}",0,30000,&a));
    CHECK(!advice_parse("{\"side\":\"long\",\"confidence\":0.8}garbage",0,30000,&a));
    Engine e;c.deterministic=false;c.ai=true;engine_init(&e,&c);
    CHECK(step(&e,tick(0,50000),NULL).kind==0);CHECK(step(&e,tick(1,50000),NULL).kind==0);
    CHECK(advice_parse("{\"side\":\"short\",\"confidence\":0.8}",1800000000000,30000,&a));
    Event v=step(&e,tick(2,50000),&a);CHECK(v.kind==1);CHECK(v.side==-1);CHECK(v.skill==AI_SKILL);
    engine_init(&e,&c);step(&e,tick(0,50000),NULL);a.expires_ms=1;CHECK(step(&e,tick(2,50000),&a).kind==0);
    a.expires_ms=1800000100000;a.observed_ms=1800000050000;CHECK(step(&e,tick(3,50000),&a).kind==0);
    setup();c.ai=true;engine_init(&e,&c);step(&e,tick(0,50000),NULL);CHECK(step(&e,tick(1,50000),NULL).kind==1); /* AI outage does not veto deterministic. */
    AIWorker worker;char err[128];strcpy(c.ai_key_env,"PERPLAB_TEST_MISSING_KEY");unsetenv(c.ai_key_env);CHECK(ai_start(&worker,&c,err,sizeof(err))<0);
}
static void test_json_and_config(void) {
    setup();char err[256];CHECK(config_load(&c,"config/paper.json",err,sizeof(err))==0);CHECK(knowledge_load(&k,"knowledge/policy.json",err,sizeof(err))==0);
    c.leverage=6;CHECK(config_validate(&c,err,sizeof(err))<0);c.leverage=2;strcpy(c.symbol,"BTCUSD");CHECK(config_validate(&c,err,sizeof(err))<0);
    const char *body="{\"result\":\"success\",\"serverTime\":\"2026-12-20T18:13:01.649Z\",\"ticker\":{\"symbol\":\"PF_XBTUSD\",\"tag\":\"perpetual\",\"bid\":46753,\"ask\":46754,\"bidSize\":0.15,\"askSize\":0.1,\"markPrice\":46752,\"relativeFundingRate\":0.00000663,\"suspended\":false,\"postOnly\":false}}";
    Tick t;CHECK(ticker_parse(body,"PF_XBTUSD",0,&t)==0);CHECK(t.time_ms==1797790381649);NEAR(t.ask,46754,.001);
    CHECK(ticker_parse(body,"PF_ETHUSD",0,&t)<0);CHECK(ticker_parse("{}","PF_XBTUSD",0,&t)<0);
    const char *inst="{\"result\":\"success\",\"instruments\":[{\"symbol\":\"PF_XBTUSD\",\"type\":\"flexible_futures\",\"tradeable\":true,\"suspended\":false,\"postOnly\":false,\"tickSize\":1,\"contractSize\":1,\"contractValueTradePrecision\":4}]}";
    Instrument i;CHECK(instrument_parse(inst,"PF_XBTUSD",&i)==0);NEAR(i.qty_step,.0001,1e-12);CHECK(instrument_parse(inst,"PI_XBTUSD",&i)<0);
}
static void test_stream(void) {
    Tick reference=tick(0,50000),t;
    reference.suspended=true;
    const char *body="{\"channel\":\"ticker\",\"type\":\"update\",\"data\":[{\"symbol\":\"PF_XBTUSD\",\"bid\":46753,\"ask\":46754,\"bid_qty\":0.15,\"ask_qty\":0.1,\"timestamp\":\"2026-12-20T18:13:01.649123Z\"}]}";
    CHECK(stream_parse(body,"PF_XBTUSD",&reference,&t)==1);
    CHECK(t.time_ms==UINT64_C(1797790381649));CHECK(t.received_ms>0);
    NEAR(t.bid,46753,.001);NEAR(t.ask,46754,.001);NEAR(t.mark,46753.5,.001);
    NEAR(t.bid_size,.15,1e-9);NEAR(t.ask_size,.1,1e-9);
    CHECK(t.suspended);NEAR(t.funding_hourly,reference.funding_hourly,1e-12);
    CHECK(stream_parse(body,"PF_ETHUSD",&reference,&t)==0);
    CHECK(stream_parse("{\"channel\":\"heartbeat\"}","PF_XBTUSD",&reference,&t)==0);
    CHECK(stream_parse("{\"success\":false,\"error\":\"invalid symbol\"}","PF_XBTUSD",&reference,&t)==-1);
    CHECK(stream_parse("{\"channel\":\"ticker\",\"type\":\"update\",\"data\":[]}","PF_XBTUSD",&reference,&t)==-1);
    CHECK(stream_parse("{\"channel\":\"ticker\",\"type\":\"update\",\"data\":[{\"symbol\":\"PF_XBTUSD\"}]}","PF_XBTUSD",&reference,&t)==-1);
    CHECK(stream_parse("invalid JSON","PF_XBTUSD",&reference,&t)==-1);
    char invalid[1024];snprintf(invalid,sizeof(invalid),"%s",body);
    char *stamp=strstr(invalid,"2026-12-20");CHECK(stamp!=NULL);*stamp='x';
    CHECK(stream_parse(invalid,"PF_XBTUSD",&reference,&t)==-1);
}
static void test_memory(void) {
    setup();char path[]="/tmp/perplab-memory-XXXXXX";int fd=mkstemp(path);CHECK(fd>=0);close(fd);
    char err[256];Memory m={.lock_fd=-1},other={.lock_fd=-1};Engine e;engine_init(&e,&c);
    CHECK(memory_open(&m,path,"test",&c,&e,err,sizeof(err))==0);
    Engine dummy;engine_init(&dummy,&c);CHECK(memory_open(&other,path,"test",&c,&dummy,err,sizeof(err))<0);
    Tick t=tick(0,50000);Event v=step(&e,t,NULL);CHECK(memory_save(&m,&e,&t,&v)==0);
    t=tick(1,50000);v=step(&e,t,NULL);CHECK(v.kind==1);CHECK(memory_save(&m,&e,&t,&v)==0);
    memory_close(&m);Engine restored;engine_init(&restored,&c);
    CHECK(memory_open(&m,path,"test",&c,&restored,err,sizeof(err))==0);
    CHECK(memcmp(&e,&restored,sizeof(e))==0);CHECK(step(&restored,t,NULL).kind==0);CHECK(restored.entries==1);
    t=tick(3,50000);v=step(&restored,t,NULL);CHECK(v.kind==2);
    CHECK(sqlite3_exec(m.db,"CREATE TRIGGER reject_fill BEFORE INSERT ON fills BEGIN SELECT RAISE(FAIL,'test'); END;",NULL,NULL,NULL)==SQLITE_OK);
    CHECK(memory_save(&m,&restored,&t,&v)<0);memory_close(&m);
    engine_init(&restored,&c);CHECK(memory_open(&m,path,"test",&c,&restored,err,sizeof(err))==0);
    CHECK(memcmp(&e,&restored,sizeof(e))==0); /* Failed transaction restores state and fills together. */
    memory_close(&m);CHECK(memory_open(&m,path,"different-source",&c,&e,err,sizeof(err))<0);
    unlink(path);char lock[256];snprintf(lock,sizeof(lock),"%s.lock",path);unlink(lock);
}
static void test_attribution(void) {
    setup();c.deterministic=false;c.ai=true;Engine e;engine_init(&e,&c);Advice a;
    CHECK(agent_for_skill(AI_SKILL)==AGENT_AI);CHECK(agent_for_skill(PULSE)==AGENT_DETERMINISTIC);CHECK(agent_for_skill(-1)==AGENT_UNKNOWN);
    CHECK(advice_parse("{\"side\":\"short\",\"confidence\":0.8}",1800000000000,30000,&a));
    step(&e,tick(0,50000),NULL);Tick t=tick(1,50000);Event v=step(&e,t,&a);
    CHECK(v.kind==1);CHECK(v.entry_agent==AGENT_AI);CHECK(v.decision_agent==AGENT_AI);CHECK(v.ai_influence==AI_ENTRY_SIGNAL);
    Memory m={.lock_fd=-1};Engine initial;engine_init(&initial,&c);char err[256];
    CHECK(memory_open(&m,":memory:","attribution",&c,&initial,err,sizeof(err))==0);
    CHECK(memory_save(&m,&e,&t,&v)==0);
    c.ai=false;c.deterministic=false;t=tick(3,50000);v=step(&e,t,NULL);
    CHECK(v.kind==2);CHECK(v.skill==AI_SKILL);CHECK(v.entry_agent==AGENT_AI);CHECK(v.decision_agent==AGENT_DETERMINISTIC);CHECK(v.ai_influence==AI_NONE);
    CHECK(e.skills[AI_SKILL].trades==1);CHECK(e.skills[EXPLORE].trades==0);
    CHECK(memory_save(&m,&e,&t,&v)==0);
    sqlite3_stmt *s=NULL;CHECK(sqlite3_prepare_v2(m.db,"SELECT entry_agent,decision_agent,ai_influence FROM fills ORDER BY id",-1,&s,NULL)==SQLITE_OK);
    CHECK(sqlite3_step(s)==SQLITE_ROW);CHECK(!strcmp((const char *)sqlite3_column_text(s,0),"ai"));CHECK(!strcmp((const char *)sqlite3_column_text(s,1),"ai"));CHECK(!strcmp((const char *)sqlite3_column_text(s,2),"entry_signal"));
    CHECK(sqlite3_step(s)==SQLITE_ROW);CHECK(!strcmp((const char *)sqlite3_column_text(s,0),"ai"));CHECK(!strcmp((const char *)sqlite3_column_text(s,1),"deterministic"));CHECK(!strcmp((const char *)sqlite3_column_text(s,2),"none"));
    sqlite3_finalize(s);memory_close(&m);
    setup();c.ai=true;Engine baseline=opened();engine_init(&e,&c);step(&e,tick(0,50000),NULL);v=step(&e,tick(1,50000),&a);
    CHECK(v.kind==1);CHECK(v.entry_agent==AGENT_DETERMINISTIC);CHECK(v.decision_agent==AGENT_DETERMINISTIC);CHECK(v.ai_influence==AI_REDUCED_SIZE);CHECK(v.qty<baseline.qty);
    CHECK(advice_parse("{\"side\":\"long\",\"confidence\":0.8}",1800000000000,30000,&a));
    engine_init(&e,&c);step(&e,tick(0,50000),NULL);v=step(&e,tick(1,50000),&a);
    CHECK(v.entry_agent==AGENT_DETERMINISTIC);CHECK(v.ai_influence==AI_ALIGNED);NEAR(v.qty,baseline.qty,1e-10);
}
static void test_attribution_migration(void) {
    setup();char path[]="/tmp/perplab-attribution-XXXXXX";int fd=mkstemp(path);CHECK(fd>=0);close(fd);
    sqlite3 *db=NULL;CHECK(sqlite3_open(path,&db)==SQLITE_OK);
    CHECK(sqlite3_exec(db,"CREATE TABLE fills(id INTEGER PRIMARY KEY,time_ms INTEGER,kind TEXT,side INTEGER,skill TEXT,price REAL,qty REAL,fee REAL,net REAL,reason TEXT); INSERT INTO fills(id,kind,skill,reason) VALUES(1,'open','ai','agent_entry'),(2,'close','ai','time_exit'),(3,'close','unrecognized','unknown_exit');",NULL,NULL,NULL)==SQLITE_OK);sqlite3_close(db);
    Memory m={.lock_fd=-1};Engine e;engine_init(&e,&c);char err[256];
    CHECK(memory_open(&m,path,"legacy",&c,&e,err,sizeof(err))==0);
    sqlite3_stmt *s=NULL;CHECK(sqlite3_prepare_v2(m.db,"SELECT entry_agent,decision_agent,ai_influence FROM fills ORDER BY id",-1,&s,NULL)==SQLITE_OK);
    CHECK(sqlite3_step(s)==SQLITE_ROW);CHECK(!strcmp((const char *)sqlite3_column_text(s,0),"ai"));CHECK(!strcmp((const char *)sqlite3_column_text(s,1),"ai"));
    CHECK(sqlite3_step(s)==SQLITE_ROW);CHECK(!strcmp((const char *)sqlite3_column_text(s,0),"ai"));CHECK(!strcmp((const char *)sqlite3_column_text(s,1),"deterministic"));CHECK(!strcmp((const char *)sqlite3_column_text(s,2),"not_recorded"));
    CHECK(sqlite3_step(s)==SQLITE_ROW);CHECK(!strcmp((const char *)sqlite3_column_text(s,0),"unknown"));CHECK(!strcmp((const char *)sqlite3_column_text(s,1),"unknown"));
    sqlite3_finalize(s);memory_close(&m);
    CHECK(memory_open(&m,path,"legacy",&c,&e,err,sizeof(err))==0);
    CHECK(sqlite3_prepare_v2(m.db,"SELECT count(*) FROM fills",-1,&s,NULL)==SQLITE_OK);CHECK(sqlite3_step(s)==SQLITE_ROW);CHECK(sqlite3_column_int(s,0)==3);sqlite3_finalize(s);memory_close(&m);
    unlink(path);char lock[256];snprintf(lock,sizeof(lock),"%s.lock",path);unlink(lock);
}
static void test_costs_and_budget(void) {
    setup();Engine e;engine_init(&e,&c);e.skills[EXPLORE].trades=10;e.skills[EXPLORE].wins=10;
    step(&e,tick(0,50000),NULL);Event v=step(&e,tick(1,50000),NULL);CHECK(v.kind==1);
    CHECK(v.qty*v.price<=c.order_usd);CHECK(v.qty<=.1);NEAR(v.qty/instrument.qty_step,round(v.qty/instrument.qty_step),1e-9);
    CHECK(v.price>=50000.5);CHECK(v.fee>0);
    setup();c.fee_bps=0;c.slippage_bps=0;e=opened();v=step(&e,tick(3,50000),NULL);CHECK(v.kind==2);CHECK(v.net<0); /* Even zero fees pay spread. */
}
static void test_adaptive_policy(void) {
    config_defaults(&c);knowledge_defaults(&k);c.ai=true;
    Config out;Knowledge out_k;char err[256];
    json_object *payload=policy_payload(&c,&k),*cfg=NULL,*knowledge=NULL;
    CHECK(policy_validate(json_object_to_json_string(payload),&c,&k,&out,&out_k,err,sizeof(err))==0);
    json_object_object_get_ex(payload,"config",&cfg);json_object_object_get_ex(payload,"knowledge",&knowledge);
    json_object_object_add(cfg,"max_hold_ms",json_object_new_int(180000));
    json_object_object_add(cfg,"min_move_bps",json_object_new_double(5));
    CHECK(policy_validate(json_object_to_json_string(payload),&c,&k,&out,&out_k,err,sizeof(err))==0);
    CHECK(out.max_hold_ms==180000);NEAR(out.order_usd,c.order_usd,1e-10);NEAR(out.stop_bps,c.stop_bps,1e-10);NEAR(out.leverage,c.leverage,1e-10);
    json_object_object_add(cfg,"order_usd",json_object_new_double(99999));
    CHECK(policy_validate(json_object_to_json_string(payload),&c,&k,&out,&out_k,err,sizeof(err))!=0);json_object_object_del(cfg,"order_usd");
    json_object_object_add(cfg,"tool_costs",json_object_new_boolean(false));
    CHECK(policy_validate(json_object_to_json_string(payload),&c,&k,&out,&out_k,err,sizeof(err))!=0);json_object_object_add(cfg,"tool_costs",json_object_new_boolean(true));
    json_object_object_add(knowledge,"slow_ms",json_object_new_double(100));
    CHECK(policy_validate(json_object_to_json_string(payload),&c,&k,&out,&out_k,err,sizeof(err))!=0);json_object_put(payload);
    setup();c.min_move_bps=5;Engine e;engine_init(&e,&c);
    step(&e,tick(0,50000),NULL);Event v=step(&e,tick(1,50000),NULL);CHECK(v.kind==0);CHECK(!strcmp(v.reason,"movement_below_entry_threshold"));
    setup();e=opened();c.min_move_bps=30;c.ai_confidence_min=.95;
    v=step(&e,tick(3,50000),NULL);CHECK(v.kind==2); /* Entry tuning never disables exits. */
    setup();c.ai=true;c.ai_priority=true;engine_init(&e,&c);
    Advice a={.side=-1,.confidence=.9,.observed_ms=1800000000000,.expires_ms=1800000030000,.valid=true};
    step(&e,tick(0,50000),NULL);v=step(&e,tick(1,50000),&a);CHECK(v.kind==1);CHECK(v.entry_agent==AGENT_AI);CHECK(v.side==-1);
    c.ai_confidence_min=.95;engine_init(&e,&c);step(&e,tick(0,50000),NULL);v=step(&e,tick(1,50000),&a);CHECK(v.entry_agent==AGENT_DETERMINISTIC);
}
static void test_deterministic_cost_gate(void) {
    setup();c.deterministic_cost_gate=true;c.explore=false;
    Engine e;engine_init(&e,&c);Tick t=tick(0,50000);t.bid_size=10;t.ask_size=.1;
    step(&e,t,NULL);t=tick(1,50000);t.bid_size=10;t.ask_size=.1;
    Event v=step(&e,t,NULL);CHECK(fabs(e.features.pulse)>k.pulse_threshold);
    CHECK(v.kind==0);CHECK(!strcmp(v.reason,"deterministic_cost_gate"));
    Features f={.mid=50000,.fast=49980,.slow=49880};
    EntryQuality q=entry_quality(&f,&c,&instrument,&t,1,PULSE);
    CHECK(q.passes);CHECK(q.roundtrip_bps>12);NEAR(q.required_bps-q.roundtrip_bps,2,1e-10);
    double price=50006,exit_price=49994;
    NEAR(q.roundtrip_bps,((price-exit_price)+c.fee_bps/10000*(price+exit_price))/price*10000+t.funding_hourly*c.max_hold_ms/3600000*10000,1e-8);
    CHECK(!entry_quality(&f,&c,&instrument,&t,-1,PULSE).passes);
    f.fast=50020;f.slow=50120;CHECK(entry_quality(&f,&c,&instrument,&t,-1,PULSE).passes);
    f.fast=49980;f.slow=50100;CHECK(entry_quality(&f,&c,&instrument,&t,1,RECOIL).passes);
    CHECK(!entry_quality(&f,&c,&instrument,&t,-1,RECOIL).passes);
    CHECK(!entry_quality(&f,&c,&instrument,&t,1,EXPLORE).passes);
    f.fast=50020;q=entry_quality(&f,&c,&instrument,&t,1,RECOIL);CHECK(!q.passes);CHECK(!strcmp(q.reason,"deterministic_price_confirmation"));
    f.fast=49980;f.pressure=-.8;q=entry_quality(&f,&c,&instrument,&t,1,RECOIL);CHECK(!q.passes);CHECK(!strcmp(q.reason,"deterministic_book_headwind"));
    f.pressure=0;CHECK(entry_quality(&f,&c,&instrument,&t,1,RECOIL).passes);
    double original=entry_quality(&f,&c,&instrument,&t,1,RECOIL).required_bps;
    c.fee_bps=20;CHECK(entry_quality(&f,&c,&instrument,&t,1,RECOIL).required_bps>original);
    setup();c.explore=false;c.recoil=false;c.deterministic_cost_gate=true;engine_init(&e,&c);
    bool entered=false;
    for(unsigned n=0;n<30;n++){v=step(&e,tick(n,50000+20*n),NULL);entered|=v.kind==1;}
    CHECK(entered); /* Actual directional movement can clear the hurdle. */
    setup();e=opened();c.deterministic_cost_gate=true;v=step(&e,tick(3,50000),NULL);CHECK(v.kind==2);
    setup();c.deterministic_cost_gate=true;c.ai=true;c.ai_priority=true;engine_init(&e,&c);
    Advice a={.valid=true,.side=1,.confidence=.9,.observed_ms=tick(0,50000).time_ms,.expires_ms=tick(20,50000).time_ms};
    step(&e,tick(0,50000),NULL);v=step(&e,tick(1,50000),&a);CHECK(v.kind==1&&v.entry_agent==AGENT_AI);
    c.ai_priority=false;engine_init(&e,&c);step(&e,tick(0,50000),NULL);
    v=step(&e,tick(1,50000),&a);CHECK(v.kind==0); /* No silent fallback after a rejected deterministic signal. */
    config_defaults(&c);c.deterministic_cost_gate=true;
    json_object *payload=policy_payload(&c,&k),*cfg=NULL;Config out;Knowledge out_k;char err[128];
    json_object_object_get_ex(payload,"config",&cfg);
    CHECK(policy_validate(json_object_to_json_string(payload),&c,&k,&out,&out_k,err,sizeof(err))==0&&out.deterministic_cost_gate);
    json_object_object_del(cfg,"deterministic_cost_gate");json_object_object_del(cfg,"ai_event_driven");
    CHECK(policy_validate(json_object_to_json_string(payload),&c,&k,&out,&out_k,err,sizeof(err))==0&&!out.deterministic_cost_gate&&!out.ai_event_driven);
    json_object_object_del(cfg,"pulse");CHECK(policy_validate(json_object_to_json_string(payload),&c,&k,&out,&out_k,err,sizeof(err))!=0);
    json_object_put(payload);
}
static void test_latency(void) {
    LatencyStats stats={0};CHECK(latency_json(&stats)==NULL);
    for(unsigned n=1;n<=200;n++)latency_record(&stats,(uint64_t)n*NS_MS,1000+n);
    json_object *o=latency_json(&stats);double value;
    CHECK(json_number(o,"last_ms",&value));NEAR(value,200,1e-10);
    CHECK(json_number(o,"mean_ms",&value));NEAR(value,136.5,1e-10);
    CHECK(json_number(o,"p50_ms",&value));NEAR(value,136,1e-10);
    CHECK(json_number(o,"p95_ms",&value));NEAR(value,194,1e-10);
    CHECK(stats.count==200&&stats.used==128);json_object_put(o);
    EngineLatency timings={0};Tick t={.received_ns=300*NS_MS};
    Event v={.kind=1,.decision_agent=AGENT_AI,.entry_agent=AGENT_AI,.execution_ns=2*NS_MS,.ai_input_ns=100*NS_MS};
    latency_fill(&timings,&v,&t,310*NS_MS,5*NS_MS,2000);
    CHECK(timings.execution[AGENT_AI].count==1);CHECK(timings.persistence[AGENT_AI].last_ns==5*NS_MS);
    CHECK(timings.trading[AGENT_AI].last_ns==10*NS_MS);CHECK(timings.ai_signal_trading.last_ns==210*NS_MS);
    v.kind=2;v.decision_agent=AGENT_DETERMINISTIC;
    latency_fill(&timings,&v,&t,320*NS_MS,6*NS_MS,3000);
    CHECK(timings.execution[AGENT_DETERMINISTIC].count==1);CHECK(timings.execution[AGENT_AI].count==1);CHECK(timings.ai_signal_trading.count==1);
    v.kind=0;latency_fill(&timings,&v,&t,330*NS_MS,6*NS_MS,4000);CHECK(timings.execution[AGENT_DETERMINISTIC].count==1);
    v.kind=1;t.received_ns=0;latency_fill(&timings,&v,&t,330*NS_MS,6*NS_MS,4000);CHECK(timings.trading[AGENT_DETERMINISTIC].count==1);
    setup();c.ai=true;c.deterministic=false;Engine e;engine_init(&e,&c);
    Advice advice={.side=1,.confidence=.9,.observed_ms=1800000000000,.expires_ms=1800000030000,.input_ns=123,.valid=true};
    step(&e,tick(0,50000),NULL);v=step(&e,tick(1,50000),&advice);CHECK(v.kind==1);CHECK(v.ai_input_ns==123);
    v=step(&e,tick(3,50000),NULL);CHECK(v.kind==2);CHECK(v.ai_input_ns==0);
}
static void test_schedule_and_opportunities(void) {
    config_defaults(&c);knowledge_defaults(&k);AISchedule schedule={0};Features f={0};
    uint64_t base=UINT64_C(100000)*NS_MS;
    CHECK(ai_schedule_due(&c,&schedule,&f,0,base)==1);ai_schedule_started(&schedule,&f,0,base);
    f.pulse=.8;CHECK(ai_schedule_due(&c,&schedule,&f,0,base+5000*NS_MS)==0);
    CHECK(ai_schedule_due(&c,&schedule,&f,0,base+15000*NS_MS)==1);
    c.ai_event_driven=true;CHECK(ai_schedule_due(&c,&schedule,&f,0,base+4999*NS_MS)==0);
    CHECK(ai_schedule_due(&c,&schedule,&f,0,base+5000*NS_MS)==2);
    memset(&schedule,0,sizeof(schedule));
    for(unsigned n=0;n<8;n++) {f.pulse=n%2?.8:-.8;uint64_t stamp=base+n*5000*NS_MS;CHECK(ai_schedule_due(&c,&schedule,&f,0,stamp)>0);ai_schedule_started(&schedule,&f,0,stamp);}
    f.pulse=-.8;CHECK(ai_schedule_due(&c,&schedule,&f,0,base+40000*NS_MS)==0);
    CHECK(ai_schedule_due(&c,&schedule,&f,0,base+60000*NS_MS)>0);
    ai_schedule_started(&schedule,&f,1,base+60000*NS_MS);
    CHECK(ai_schedule_due(&c,&schedule,&f,0,base+65000*NS_MS)==2);
    setup();c.ai=true;Engine e;engine_init(&e,&c);step(&e,tick(0,50000),NULL);
    Engine before=e;Tick t=tick(1,50000);Advice a={.side=1,.confidence=.9,.valid=true,.observed_ms=t.time_ms,.expires_ms=t.time_ms+30000,.request_id=42};
    Event v=step(&e,t,&a);json_object *o=opportunity_payload(&before,&e,&c,&k,&instrument,&t,&a,&v),*value=NULL;
    CHECK(json_object_object_get_ex(o,"gate",&value));CHECK(!strcmp(json_object_get_string(value),"ai_aligned"));json_object_put(o);
    before=e;a.expires_ms=t.received_ms-1;v.kind=0;snprintf(v.reason,sizeof(v.reason),"hold");
    o=opportunity_payload(&before,&e,&c,&k,&instrument,&t,&a,&v);CHECK(json_object_object_get_ex(o,"gate",&value));CHECK(!strcmp(json_object_get_string(value),"position_open"));
    CHECK(json_object_object_get_ex(o,"ai_state",&value));CHECK(!strcmp(json_object_get_string(value),"expired"));json_object_put(o);
    a.valid=false;a.request_pending=true;o=opportunity_payload(&before,&e,&c,&k,&instrument,&t,&a,&v);
    CHECK(json_object_object_get_ex(o,"ai_state",&value));CHECK(!strcmp(json_object_get_string(value),"pending"));json_object_put(o);
    config_defaults(&c);knowledge_defaults(&k);json_object *payload=policy_payload(&c,&k),*cfg=NULL;Config out;Knowledge out_k;char err[128];
    json_object_object_get_ex(payload,"config",&cfg);json_object_object_del(cfg,"ai_event_driven");
    c.ai_event_driven=true;CHECK(policy_validate(json_object_to_json_string(payload),&c,&k,&out,&out_k,err,sizeof(err))==0);CHECK(!out.ai_event_driven);
    json_object_object_add(cfg,"ai_event_driven",json_object_new_boolean(true));json_object_object_del(cfg,"pulse");
    CHECK(policy_validate(json_object_to_json_string(payload),&c,&k,&out,&out_k,err,sizeof(err))!=0);json_object_put(payload);
}
int main(void) {
    CHECK(curl_global_init(CURL_GLOBAL_DEFAULT)==0);
    test_entries();test_accounting();test_bad_ticks();test_exits();test_ai();test_json_and_config();test_stream();test_memory();test_attribution();test_attribution_migration();test_costs_and_budget();test_adaptive_policy();test_latency();test_schedule_and_opportunities();
    test_deterministic_cost_gate();curl_global_cleanup();printf("PASS %u assertions: entries, toggles, costs, exits, risk, AI validation, data parsing, restart, atomic rollback\n",assertions);return 0;
}
