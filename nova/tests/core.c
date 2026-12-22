#include "nova.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
static NEngine e;
static void init(void){NConfig c;n_defaults(&c);n_init(&e,&c,100000);}
static void quote(int i,double mid,uint64_t at){n_quote(&e,i,mid-.001,mid+.001,1000,100,at,at);}
static void trend(int g,uint64_t start,int count,double base) {
  for(int k=0;k<count;k++)quote(g,base+k*.02,start+(uint64_t)k*1000);
}
static void accounting(void) {
  init();trend(0,101000,80,100);assert(e.stats[0][0].entries>0);
  assert(e.positions[0].qty>0||e.stats[0][0].closed>0);
  for(int k=0;k<10;k++)quote(0,90,190000+(uint64_t)k*1000);
  assert(e.stats[0][0].closed>0);assert(e.stats[0][0].loss_sum>0);
  assert(e.stats[0][0].fees>0);
  NPosition *p=&e.positions[0];
  double qty=p->qty,px=(p->side>0?e.assets[0].bid:e.assets[0].ask)*(1-p->side*e.cfg.slippage_bps/10000);
  double expected=e.cash+(px-p->entry)*qty*p->side-qty*px*e.cfg.crypto_fee_bps/10000-p->funding;
  assert(fabs(e.equity-expected)<1e-8);
}
static void independent(void) {
  init();trend(3,101000,80,100);
  assert(e.assets[4].samples==0&&e.assets[4].impulse==0);
  assert(e.stats[4][0].entries==0);
  init();e.market_open_ms=100000;e.market_close_ms=10000000;e.calendar_checked_ms=100000;
  for(int k=0;k<80;k++) {
    uint64_t t=101000+(uint64_t)k*1000;quote(3,100+k*.02,t);quote(4,100+k*.02,t);
  }
  assert(fabs(e.stats[3][0].signal-e.stats[4][0].signal)>.05);
}
static void validity(void) {
  init();quote(0,100,101000);uint64_t n=e.ticks;
  n_quote(&e,0,NAN,100,10,10,102000,102000);
  n_quote(&e,0,102,100,10,10,102000,102000);
  n_quote(&e,0,99,100,10,10,90000,102000);
  n_quote(&e,0,99,100,10,10,110000,102000);
  assert(e.ticks==n&&e.invalid==4);
  n_disconnect(&e,0);assert(!e.assets[0].valid);
  quote(0,102,103000);assert(e.assets[0].samples==1);
}
static void options(void) {
  init();e.market_open_ms=100000;e.market_close_ms=10000000;e.calendar_checked_ms=100000;
  NAsset a={.kind=OPTION,.group=3,.direction=1,.strike=101,.expiry_ms=90000000};strcpy(a.symbol,"SPY261224C00101000");
  int i=n_contract(&e,&a);assert(i>=5);
  for(int k=0;k<50;k++) {
    uint64_t t=101000+(uint64_t)k*1000;
    quote(i,2,t);quote(3,100+k*.02,t);
  }
  assert(e.stats[3][0].entries==1);assert(e.positions[3].asset==i);
  assert(e.positions[3].qty==floor(e.positions[3].qty));assert(e.positions[3].qty>=1);
  double cost=e.positions[3].qty*e.positions[3].entry*100+e.positions[3].entry_fee;
  assert(cost<=e.cfg.option_size&&fabs(e.cash-(e.cfg.capital-cost))<1e-8);
  quote(i,2.7,151000);quote(i,2.7,152000);
  assert(e.stats[3][0].closed==1&&e.stats[3][0].net>0);
  assert(fabs(e.cash-e.cfg.capital-e.stats[3][0].net)<1e-8);
  assert(e.stats[4][0].entries==0);
}
static void puts_and_session(void) {
  init();e.market_open_ms=100000;e.market_close_ms=10000000;e.calendar_checked_ms=100000;
  NAsset a={.kind=OPTION,.group=4,.direction=-1,.strike=100,.expiry_ms=90000000};strcpy(a.symbol,"QQQ261224P00100000");int i=n_contract(&e,&a);
  for(int k=0;k<50;k++){uint64_t t=101000+k*1000;quote(i,2,t);n_quote(&e,4,100-k*.02-.001,100-k*.02+.001,100,1000,t,t);}
  assert(e.positions[4].qty>=1&&e.positions[4].asset==i);
  e.market_close_ms=400000;quote(i,2,153000);quote(i,2,154000);
  assert(e.stats[4][0].closed==1);
  for(int k=0;k<40;k++){uint64_t t=155000+k*1000;quote(i,2,t);quote(4,110+k*.02,t);}
  assert(e.stats[4][0].entries==1&&e.stats[4][0].skipped[SESSION_CLOSED]>0);
}
static void ai_and_risk(void) {
  init();NPolicy p={0};json_object *o=json_tokener_parse("{\"weights\":[0.6,0.3,0.1],\"threshold\":0.2,\"rationale\":\"test policy\"}");
  assert(n_policy_validate(o,&p));json_object_put(o);
  o=json_tokener_parse("{\"weights\":[1,1,1],\"threshold\":0.1,\"rationale\":\"invalid\"}");assert(!n_policy_validate(o,&p));json_object_put(o);
  p=(NPolicy){.weights={.6,.3,.1},.threshold=.2,.expires_ms=900000};e.policies[0]=p;e.next_owner[0]=1;
  trend(0,101000,50,100);assert(e.stats[0][1].entries>0&&e.stats[0][0].entries==0);
  e.cash-=500;quote(0,100,152000);quote(0,100,153000);assert(e.halted);
  assert(e.positions[0].asset==-1);assert(e.stats[0][1].closed==1);
  trend(0,154000,50,100);assert(e.stats[0][0].entries==0);
}
static void timeouts(void) {
  init();trend(0,101000,24,100);assert(e.positions[0].asset>=0);
  n_disconnect(&e,0);assert(!e.assets[0].valid);
  uint64_t seq=e.event_seq; n_revalidate(&e);assert(e.event_seq>=seq);
  json_object *s=json_object_new_string("2026-12-22T09:30:00.123456789-05:00");
  json_object *z=json_object_new_string("2026-12-22T14:30:00.123Z");
  assert(n_timestamp(s)==n_timestamp(z)&&n_timestamp(s)>0);json_object_put(s);json_object_put(z);
}
static void sparse_liquidity(void) {
  init();
  /* A quiet valid market must not re-enter warmup every six seconds. */
  for(int k=0;k<30;k++)n_quote(&e,0,100+k*.1,100.001+k*.1,.1,.1,101000+k*6000,101000+k*6000);
  assert(e.assets[0].samples==30);assert(e.stats[0][0].entries>0);
  init();e.market_open_ms=100000;e.market_close_ms=10000000;e.calendar_checked_ms=100000;
  NAsset a={.kind=OPTION,.group=3,.direction=1,.strike=101,.expiry_ms=90000000};strcpy(a.symbol,"SPY261224C00101000");int i=n_contract(&e,&a);
  for(int k=0;k<50;k++){uint64_t t=101000+k*1000;n_quote(&e,i,1.99,2.01,1,1,t,t);quote(3,100+k*.02,t);}
  assert(e.positions[3].qty==1); /* one displayed contract is a valid whole fill */
  init();quote(0,100,101000);uint64_t n=e.ticks;
  quote(0,101,101000);assert(e.ticks==n+1); /* two updates in one millisecond */
  quote(0,101,101000);assert(e.ticks==n+1); /* exact duplicate is ignored */
}
static void futures_short_and_funding(void) {
  init();
  for(int k=0;k<40;k++){uint64_t t=101000+k*1000;n_quote(&e,0,100-k*.01,100.001-k*.01,1000,10000,t,t);}
  NPosition *p=&e.positions[0];assert(p->qty>0&&p->side==-1);
  assert(fabs(e.cash-(e.cfg.capital-p->entry_fee))<1e-8); /* Short sales do not create cash. */
  assert(p->entry<100);double accrued=p->funding,notional=p->qty*e.assets[0].mid;
  uint64_t at=p->accrued_ms+3600000;n_tick(&e,at);
  assert(fabs(p->funding-accrued-notional*e.cfg.funding_bps_hour/10000)<1e-8);
  accrued=p->funding;n_tick(&e,at);assert(p->funding==accrued);
  n_quote(&e,0,97.999,98.001,1000,10000,at+1,at+1);
  n_quote(&e,0,97.999,98.001,1000,10000,at+1001,at+1001);
  assert(e.stats[0][0].closed==1&&e.stats[0][0].net>0&&e.stats[0][0].funding>0);
  assert(fabs(e.cash-e.cfg.capital-e.stats[0][0].net)<1e-8);
  const NEvent *exit=&e.events[(e.event_seq-1)%N_EVENTS];assert(!strcmp(exit->kind,"exit")&&exit->side==-1&&exit->funding>0);
}
static void kraken_routing(void) {
  init();const uint64_t at=1735689600000ULL;
  json_object *o=json_tokener_parse("{\"channel\":\"ticker\",\"type\":\"update\",\"data\":[{\"symbol\":\"PF_XBTUSD\",\"bid\":99.99,\"ask\":100.01,\"bid_qty\":100,\"ask_qty\":100,\"timestamp\":\"2025-01-01T00:00:00Z\"}]}");
  assert(n_kraken_feed(&e,o,at)==1&&e.assets[0].mid==100);json_object_put(o);
  o=json_tokener_parse("{\"channel\":\"trade\",\"type\":\"snapshot\",\"data\":[{\"symbol\":\"PF_XBTUSD\",\"price\":100,\"qty\":20,\"side\":\"buy\",\"trade_id\":1,\"timestamp\":\"2025-01-01T00:00:00Z\"}]}");
  n_kraken_feed(&e,o,at);assert(e.assets[0].flow==0);
  json_object_object_add(o,"type",json_object_new_string("update"));n_kraken_feed(&e,o,at);assert(e.assets[0].flow>0);
  double flow=e.assets[0].flow;n_kraken_feed(&e,o,at);assert(e.assets[0].flow==flow);json_object_put(o);
  uint64_t ticks=e.ticks;
  o=json_tokener_parse("[{\"T\":\"q\",\"S\":\"PF_XBTUSD\",\"bp\":101,\"ap\":102,\"bs\":100,\"as\":100,\"t\":\"2025-01-01T00:00:01Z\"}]");
  n_feed(&e,o,at+1000);assert(e.ticks==ticks);json_object_put(o);
  assert(!strcmp(n_groups[0],"PF_XBTUSD")&&!strcmp(n_groups[1],"PF_ETHUSD")&&!strcmp(n_groups[2],"PF_SOLUSD"));
}
static void policy_freeze(void) {
  init();e.policies[0]=(NPolicy){.weights={.6,.3,.1},.threshold=.2,.expires_ms=900000,.revision=7};e.next_owner[0]=1;
  trend(0,101000,35,100);assert(e.positions[0].qty>0);
  NTradeMeta old=e.ext.trades[0];assert(old.policy.revision==7);
  nr.proposals[0]=(NPolicy){.weights={0,0,1},.threshold=.65,.expires_ms=900000};
  nr.proposal_exits[0]=(NExitPolicy){600,90,4};nr.proposal_ready[0]=true;n_publish(&e);
  assert(e.policies[0].revision==8&&e.ext.exits[0].min_hold_s==600);
  assert(memcmp(&old.policy,&e.ext.trades[0].policy,sizeof(NPolicy))==0);
  assert(e.ext.trades[0].exits.min_hold_s==180);
  NPosition *p=&e.positions[0];assert(p->target_bps<150&&p->target_bps>=2*e.ext.trades[0].cost_bps);
  json_object *ctx=n_agent_context(&e,0);assert(json_object_array_length(n_member(ctx,"features"))==3);json_object_put(ctx);
}
static void persistent_exit(void) {
  init();e.market_open_ms=100000;e.market_close_ms=10000000;e.calendar_checked_ms=100000;
  NAsset a={.kind=OPTION,.group=3,.direction=1,.strike=101,.expiry_ms=90000000};strcpy(a.symbol,"SPY261224C00101000");int i=n_contract(&e,&a);
  for(int k=0;k<40;k++){uint64_t t=101000+k*1000;quote(i,2,t);quote(3,100+k*.02,t);}
  NPosition *p=&e.positions[3];assert(p->qty>0);uint64_t start=p->opened_ms+130000;
  /* Stable executable premium isolates the reversal timer from stop/target exits. */
  for(int k=0;k<30;k++) {
    uint64_t t=start+k*1000;e.calendar_checked_ms=t;e.assets[3].recv_ms=e.assets[3].source_ms=t;
    for(int j=0;j<3;j++)e.ext.features[3].features[j]=k==10?1:-1;
    quote(i,2,t);
  }
  assert(p->qty>0&&p->pending==0); /* one contrary observation restarts confirmation */
  for(int k=30;k<33;k++) {
    uint64_t t=start+k*1000;e.assets[3].recv_ms=e.assets[3].source_ms=t;quote(i,2,t);
  }
  assert(e.stats[3][0].closed==1&&e.ext.performance[3][0].closed==1);
  const NEvent *v=&e.events[(e.event_seq-1)%N_EVENTS];assert(!strcmp(v->reason,"Persistent reversal"));
  json_object *o=n_event_detail(&e,v),*m=n_member(o,"decision");
  assert(n_number(o,"held_ms")>=150000&&n_number(m,"entry_price")>0&&n_number(m,"entry_seq")>0);
  assert(n_number(m,"strategy_version")==3&&n_number(m,"mae_net_bps")<0);json_object_put(o);
}
static void migration_and_sampling(void) {
  init();trend(0,101000,35,100);NEngine *copy=malloc(sizeof(*copy));assert(copy);
  e.version=2;assert(n_upgrade(copy,&e,offsetof(NEngine,ext)));
  assert(copy->version==3&&copy->cash==e.cash&&copy->positions[0].qty==e.positions[0].qty);
  assert(copy->stats[0][0].entries==e.stats[0][0].entries&&copy->ext.performance[0][0].entries==0);
  assert(copy->ext.trades[0].strategy_version==2&&copy->policies[0].expires_ms==0);
  assert(!n_upgrade(copy,&e,offsetof(NEngine,ext)-1));free(copy);
  init();trend(0,101000,25,100);uint64_t n=e.ext.features[0].count,c=e.ext.capture_seq;
  double f[3];memcpy(f,e.ext.features[0].features,sizeof(f));
  for(int k=1;k<100;k++)quote(0,100.5+k*.00001,125000+k);
  assert(e.ext.features[0].count==n&&e.ext.capture_seq==c);
  assert(!memcmp(f,e.ext.features[0].features,sizeof(f)));
  init();for(int k=0;k<100;k++)quote(0,100,101000+k*1000);
  assert(e.stats[0][0].entries==0); /* static one-sided book alone is not price evidence */
  NExitPolicy exits;json_object *o=json_tokener_parse("{\"min_hold_s\":180,\"reversal_s\":30,\"target_cost_multiple\":2.5}");
  assert(n_exit_validate(o,&exits));json_object_object_add(o,"reversal_s",json_object_new_int(0));assert(!n_exit_validate(o,&exits));json_object_put(o);
}
int main(void){accounting();independent();validity();options();puts_and_session();ai_and_risk();timeouts();
  sparse_liquidity();futures_short_and_funding();kraken_routing();policy_freeze();persistent_exit();migration_and_sampling();
  json_object *o=n_json(&e);assert(o);json_object_put(o);puts("NOVA: accounting, costs, losses, independent SPY/QQQ policies, whole contracts, puts, sessions, AI validation, drawdown, freshness and reconnect tests passed");return 0;}
