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
int main(void) {
    test_delayed_fill();test_fee_accounting_and_partial_exit();test_stale_and_reconnect();test_risk_halt();
    test_validation_and_clock();test_cost_gate_and_warmup();test_bounded_logs();test_config();
    puts("PASS: delayed execution, costs, partial fills, stale feed, risk halt, validation, warmup, rings, configuration");
}
