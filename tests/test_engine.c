#include "engine.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const int64_t T=1700000000000LL;
static void near(double a,double b) {if(fabs(a-b)>1e-7*fmax(1,fabs(b))){fprintf(stderr,"%.12f != %.12f\n",a,b);abort();}}
static Engine create(void) {
    Engine e;Config c=config_default();c.fee_bps=0;c.slippage_bps=0;c.warmup_seconds=10;c.decision_ms=1000;c.fill_latency_ms=100;
    engine_init(&e,c);e.connected=e.exchange_online=true;return e;
}
static void quote(Engine *e,int64_t t,double p,double bq,double aq) {
    assert(engine_quote(e,0,(Quote){p-0.001,p+0.001,bq,aq,t}));
}
static void step(Engine *e,int n,double p) {
    quote(e,T+n*1000,p,100,20);engine_trade(e,0,10,true);engine_step(e,T+n*1000);
}
static void test_delayed_fill(void) {
    Engine e=create();int n;
    for(n=0;n<60;n++){step(&e,n,100*exp(n*0.001));if(e.markets[0].pending)break;}
    assert(n<60&&e.fill_seq==0);
    int64_t signal=e.markets[0].pending_at;
    engine_step(&e,signal+50);assert(!e.fill_seq);
    engine_step(&e,signal+200);assert(!e.fill_seq); /* same quote cannot fill */
    step(&e,n+1,100*exp((n+1)*0.001));assert(e.fill_seq==1&&e.markets[0].qty>0);
    assert(e.fills[0].ts>signal);near(e.equity,e.cash+engine_liquidation(&e,0));
}
static void position(Engine *e) {
    e->config.fee_bps=100;e->config.slippage_bps=0;
    e->cash=899;e->config.capital=1000;e->peak=1000;
    Market *m=&e->markets[0];m->qty=1;m->entry=100;m->entry_fees=1;m->opened_at=T;
    m->pending=-1;m->pending_at=T;m->was_fresh=true;strcpy(m->pending_reason,"test exit");e->fees=1;
}
static void test_fee_accounting_and_partial_exit(void) {
    Engine e=create();position(&e);
    quote(&e,T+1000,110.001,2,20);engine_step(&e,T+1000);
    near(e.markets[0].qty,.8);near(e.realized,1.58);assert(e.markets[0].pending==-1);
    quote(&e,T+2000,110.001,100,20);engine_step(&e,T+2000);
    near(e.realized,7.9);near(e.equity,1007.9);near(e.cash,1007.9);
    near(e.fees,2.1);assert(e.closed==1&&e.wins==1&&!e.markets[0].qty);
}
static void test_stale_and_reconnect(void) {
    Engine e=create();position(&e);quote(&e,T,100,100,100);
    engine_step(&e,T+6000);assert(e.fill_seq==0&&!e.markets[0].pending&&e.markets[0].qty==1);
    step(&e,7,100);assert(e.markets[0].samples==1);
    engine_disconnect(&e);assert(!e.connected&&e.markets[0].samples==0&&e.markets[0].qty==1);
}
static void test_risk_halt(void) {
    Engine e=create();position(&e);e.markets[0].pending=0;
    quote(&e,T+1000,50,100,100);engine_step(&e,T+1000);
    assert(e.halted&&e.markets[0].pending==-1);
    quote(&e,T+2000,50,100,100);engine_step(&e,T+2000);
    assert(e.halted&&e.markets[0].qty==0&&e.realized<0);
}
static void test_validation_and_clock(void) {
    Engine e=create();assert(!engine_quote(&e,0,(Quote){NAN,1,1,1,T}));
    assert(!engine_quote(&e,0,(Quote){2,1,1,1,T}));
    assert(!engine_quote(&e,0,(Quote){1,2,0,1,T}));
    quote(&e,T,100,10,10);assert(!engine_quote(&e,0,(Quote){99,101,10,10,T-1}));
    engine_step(&e,T);int n=e.markets[0].samples;engine_step(&e,T-1);assert(e.markets[0].samples==n);
    engine_trade(&e,0,INFINITY,true);assert(e.markets[0].buy_volume==0);
}
static void test_cost_gate_and_warmup(void) {
    Engine e=create();e.config.fee_bps=80;
    for(int n=0;n<300;n++)step(&e,n,100*exp(n*0.00002));
    assert(e.fill_seq==0&&!strcmp(e.markets[0].gate,"edge below costs"));
    e=create();e.config.decision_ms=1;
    for(int n=0;n<5000;n++){quote(&e,T+n,100*exp(n*0.000002),100,20);engine_trade(&e,0,1,true);engine_step(&e,T+n);}
    assert(e.markets[0].samples==5000&&e.fill_seq==0&&!strcmp(e.markets[0].gate,"warming up"));
}
static void test_bounded_logs(void) {
    Engine e=create();for(int n=0;n<10000;n++)engine_event(&e,"test","bounded event");
    assert(e.event_seq==10000&&e.events[(10000-1)%LOG_CAP].seq==10000);
    for(int n=0;n<1000;n++)step(&e,n,100);
    assert(e.history_count==HISTORY);
}
static void test_config(void) {
    Config c=config_default();setenv("TAKER_FEE_BPS","NaN",1);assert(!config_load(&c));unsetenv("TAKER_FEE_BPS");
    setenv("DECISION_MS","0",1);assert(!config_load(&c));unsetenv("DECISION_MS");
    setenv("MAX_HOLD_SECONDS","1.5",1);assert(!config_load(&c));unsetenv("MAX_HOLD_SECONDS");
    assert(config_load(&c));
}
static void test_event_flow_cadence(void) {
    Engine fast=create(),slow=create();
    fast.config.decision_ms=10;slow.config.decision_ms=100;
    quote(&fast,T,100,10,10);quote(&slow,T,100,10,10);
    for(int ms=0;ms<=2000;ms+=10) {
        /* Identical timestamped trades with different amounts, delivered to both engines. */
        if(ms==0||ms==200||ms==700||ms==1000) {
            bool buy=ms!=700;double qty=ms==700?1.4:ms==1000?1:0.1;
            engine_trade_at(&fast,0,qty,buy,T+ms);engine_trade_at(&slow,0,qty,buy,T+ms);
        }
        engine_step(&fast,T+ms);
        if(ms%100==0)engine_step(&slow,T+ms);
    }
    near(fast.markets[0].flow,slow.markets[0].flow);
    near(fast.markets[0].flow_slow,slow.markets[0].flow_slow);
    near(fast.markets[0].buy_fast,slow.markets[0].buy_fast);
    /* New buy flow can disagree with the larger, older sell imbalance. */
    assert(fast.markets[0].flow>0&&fast.markets[0].flow_slow<0&&fast.markets[0].flow_alignment==0);
    double prior=fast.markets[0].buy_fast;
    engine_trade_at(&fast,0,100,true,T+100);near(fast.markets[0].buy_fast,prior);
}
static void test_response_and_freshness(void) {
    Engine e=create();quote(&e,T,100,10,10);engine_step(&e,T);
    quote(&e,T+100,100,30,10);engine_step(&e,T+100);
    assert(e.markets[0].quote_response>0&&e.markets[0].micro_signal>0);
    double response=e.markets[0].quote_response;
    engine_step(&e,T+1100);assert(e.markets[0].quote_response>0&&e.markets[0].quote_response<response);
    near(e.markets[0].freshness,exp(-1));
    quote(&e,T+1200,99,2,40);engine_step(&e,T+1200);
    assert(e.markets[0].quote_response<0);
    engine_disconnect(&e);assert(e.markets[0].flow_alignment==0&&e.markets[0].quote_response==0&&e.markets[0].drift_slow_bps==0);
}
static void test_trade_flow_freshness_gate(void) {
    Engine e=create();e.halted=true;
    for(int n=0;n<=20;n++) {
        quote(&e,T+n*1000,100*exp(n*.002),100,20);
        if(n<=15)engine_trade(&e,0,1,true);
        engine_step(&e,T+n*1000);
    }
    e.halted=false;
    quote(&e,T+21000,100*exp(21*.002),100,20);engine_step(&e,T+21000);
    assert(e.fill_seq==0&&e.markets[0].pending==0);
    assert(!strcmp(e.markets[0].gate,"waiting for fresh trade flow"));
    engine_trade_at(&e,0,1,true,T+21500);engine_step(&e,T+21500);
    assert(e.markets[0].pending==1&&e.fill_seq==0);
}
static void test_opportunity_candidates(void) {
    Opportunity o={0},noisy={0};
    for(int n=0;n<=200;n++) {
        double mid=100*exp(n*.0001);
        opportunity_update(&o,T+n*1000,mid-.001,mid+.001,80,2);
        double p=100+(n%2?.1:-.1);
        opportunity_update(&noisy,T+n*1000,p-.001,p+.001,80,2);
    }
    assert(o.ready&&o.kind==1&&o.candidates==3&&o.cost_blocked==3);
    assert(o.range_coverage<1&&o.required_move>164&&o.efficiency_30>.99);
    assert(noisy.momentum_threshold>o.momentum_threshold&&noisy.candidates==0);
    uint64_t count=o.candidates;int samples=o.count;
    assert(!opportunity_update(&o,T+200500,103,103.01,80,2));assert(o.count==samples);
    assert(!opportunity_update(&o,T+199000,103,103.01,80,2));assert(o.count==samples);
    opportunity_update(&o,T+207000,103,103.01,80,2);assert(!o.ready&&o.candidates==count);
    Opportunity recovery={0};
    for(int n=0;n<=125;n++) {
        double p=n<=100?100:n<=115?100-.05*(n-100):99.25+.02*(n-115);
        opportunity_update(&recovery,T+n*1000,p-.001,p+.001,80,2);
    }
    assert(recovery.ready&&recovery.kind==2&&recovery.candidates>0&&recovery.cost_blocked>0);
}
int main(void) {
    test_delayed_fill();test_fee_accounting_and_partial_exit();test_stale_and_reconnect();test_risk_halt();
    test_validation_and_clock();test_cost_gate_and_warmup();test_bounded_logs();test_config();
    test_event_flow_cadence();test_response_and_freshness();test_trade_flow_freshness_gate();
    test_opportunity_candidates();
    puts("PASS: delayed execution, costs, partial fills, stale feed, risk halt, validation, warmup, rings, event-flow cadence, quote response, freshness, configuration");
}
