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
/* Build actual uninterrupted history without preloading the trend buffer. */
static void history(int g,uint64_t start,int side) {
  /* Establish the trend, consolidate, then allow the final 20s to complete warmup. */
  for(uint64_t at=start-N_CRYPTO_TREND_MS+20000;at<start;at+=3000)
    quote(g,start-at>600000?100-side*.5:100,at);
}
static void crypto_setup(int g,int agent,int side) {
  init();
  if(agent) {
    e.next_owner[g]=1;e.policies[g]=n_baseline(g);
    e.policies[g].threshold=.4;e.policies[g].expires_ms=3000000;
    e.ext.exits[g]=(NExitPolicy){120,15,3};
  }
  for(int k=0;k<900;k++)quote(g,100-side*(k<500?.8:.2),101000+k*1000);
  assert(e.positions[g].asset==-1); /* the earlier jump lacks elapsed evidence */
  quote(g,100,1001000);
  assert(e.positions[g].pending==1&&e.positions[g].owner==agent&&e.positions[g].side==side);
}
static void selective_crypto(void) {
  for(int g=0;g<3;g++)for(int agent=0;agent<2;agent++)for(int side=-1;side<=1;side+=2) {
    crypto_setup(g,agent,side);
    uint64_t seq=e.event_seq;NEvent intent=e.events[(seq-1)%N_EVENTS];
    assert(e.ext.trades[g].exits.min_hold_s==600&&e.ext.trades[g].exits.reversal_s==90);
    assert(e.ext.trades[g].exits.target_cost_multiple==(agent?3:2.5));
    assert(e.trend[(g+1)%3].count==0);
    quote(g,100+side*.02,1001200);
    NPosition *p=&e.positions[g];assert(p->qty>0&&p->side==side);
    assert(e.ext.features[g].count==901&&e.trend[g].count==901);
    assert(p->signal!=intent.signal&&p->signal*side>=e.ext.trades[g].policy.threshold);
    assert(!memcmp(&intent,&e.events[(seq-1)%N_EVENTS],sizeof(intent)));
    const NEvent *fill=&e.events[seq%N_EVENTS];
    assert(!strcmp(fill->reason,N_CRYPTO_ENTRY_RULE)&&fill->signal==p->signal);
    assert(n_rule_totals_valid(&e)&&N_TOTALS(&e,g)->open);
    quote(g,100-side,1002000);quote(g,100-side,1003000);
    assert(!p->qty&&e.stats[g][agent].closed==1&&n_rule_totals_valid(&e));
    NStats stats;n_rule_stats(&e,g,agent,N_CRYPTO_ENTRY_RULE,&stats);
    assert(stats.closed==1&&!stats.wins&&stats.funding>0&&stats.net==e.stats[g][agent].net);
    /* Same direction but below threshold at fill, inside one sampling interval. */
    crypto_setup(g,agent,side);e.policies[g].threshold=.18;
    quote(g,100-side*.18,1001200);
    assert(e.positions[g].asset==-1&&e.cash==e.cfg.capital);
    assert(!strcmp(e.events[(e.event_seq-1)%N_EVENTS].reason,"Crypto score below frozen threshold"));
    assert(!e.stats[g][agent].entries&&n_rule_totals_valid(&e));
  }
  crypto_setup(0,0,1);quote(0,99,1001200);
  assert(!strcmp(e.events[(e.event_seq-1)%N_EVENTS].reason,"Crypto score below frozen threshold"));
  crypto_setup(0,0,1);n_disconnect(&e,0);quote(0,101,1002000);
  assert(e.positions[0].asset==-1&&e.trend[0].count==1);
  crypto_setup(1,1,-1);e.ext.trades[1].policy.expires_ms=1001100;
  quote(1,99.99,1001200);assert(!e.positions[1].qty);
  init();for(int k=0;k<900;k++)quote(2,k<800?99:99.5,101000+k*1000);
  quote(2,99.5,1001000);
  assert(!strcmp(n_crypto_setup(&e,2,1,&e.ext.features[2],NULL,&(NCryptoSetup){0}),"60-second range below trading costs"));
  quote(2,100,1006001);assert(e.trend[2].count==1);
  assert(e.positions[2].asset==-1);
  crypto_setup(0,0,1);quote(0,100,1001200);
  quote(0,99,1002000);quote(0,100,1003000);
  for(int k=1;k<299;k++)quote(0,100,1003000+k*1000);
  quote(0,100.5,1302000);assert(e.positions[0].asset==-1);
  quote(0,100.5,1303000);assert(e.positions[0].pending==1);
}
static void crypto_resumption(void) {
  for(int g=0;g<3;g++)for(int agent=0;agent<2;agent++)for(int side=-1;side<=1;side+=2) {
    crypto_setup(g,agent,side);
    NCryptoPath path=n_crypto_path(&e,g);
    assert(path.ready&&side*path.prior14>50&&path.prior4==0&&side*path.location==1);
    assert(side*path.move15>19&&path.move15==path.move60);
    json_object *ctx=n_agent_context(&e,g);
    assert(json_object_get_boolean(n_member(n_member(ctx,"crypto_path"),"ready")));
    json_object_put(ctx);
    /* Keep the full score above the threshold but reverse actual taker flow at fill. */
    e.assets[g].flow=-side;
    quote(g,100+side*.02,1001200);
    assert(!e.stats[g][agent].entries&&e.positions[g].asset==-1);
    assert(!strcmp(e.events[(e.event_seq-1)%N_EVENTS].reason,"Opposing crypto taker flow"));

    crypto_setup(g,agent,side);
    NFeatures *f=&e.ext.features[g];
    double efficiency=f->efficiency;
    f->efficiency=side*.4;
    assert(strstr(n_crypto_setup(&e,g,side,f,NULL,&(NCryptoSetup){0}),"choppy"));f->efficiency=efficiency;
    NCryptoTrend *t=&e.trend[g];
    /* Move the start of the advance inside the preceding four minutes. */
    t->mid[600]=100-side*.8;
    assert(strstr(n_crypto_setup(&e,g,side,f,NULL,&(NCryptoSetup){0}),"momentum"));
    t->mid[600]=100;
    t->mid[885]=100;
    assert(strstr(n_crypto_setup(&e,g,side,f,NULL,&(NCryptoSetup){0}),"fading"));
    t->mid[885]=100-side*.2;
    quote(g,100,1001200);
    assert(e.positions[g].qty>0);
    const NTradeMeta *m=&e.ext.trades[g];
    if(!agent)assert(strstr(m->policy.rationale,"Pullback recovery"));
    else assert(!strcmp(m->policy.rationale,e.policies[g].rationale));
    /* Positive retracement after one cost of net gain, with the recent
       direction and range position both turning against the position. */
    for(int k=1;k<=65;k++)quote(g,100+side*.32,1001000+k*1000);
    assert(m->mfe_bps>=m->cost_bps&&m->mfe_bps<1.5*m->cost_bps);
    assert(!n_crypto_gain_exit(&e,g,5));
    NRuleTotals *totals=&e.crypto_rule_totals[g];
    strcpy(totals->entry.reason,N_CRYPTO_TREND_RULE);
    quote(g,100+side*.20,1067000);
    assert(!e.positions[g].pending);
    strcpy(totals->entry.reason,N_CRYPTO_ENTRY_RULE);
    quote(g,100+side*.20,1068000);
    assert(e.positions[g].pending==-1&&!strcmp(e.positions[g].exit_reason,"Crypto recovery faded"));
    quote(g,100+side*.20,1068099);assert(e.positions[g].qty>0);
    quote(g,100+side*.20,1068100);assert(!e.positions[g].qty&&n_rule_totals_valid(&e));
  }
  /* A single jump after a flat market cannot supply the earlier trend. */
  init();for(int k=0;k<900;k++)quote(0,100,101000+k*1000);
  quote(0,100.5,1001000);
  assert(e.positions[0].asset==-1&&strstr(e.stats[0][0].reason,"too recently"));
  n_tick(&e,1006001);assert(!n_crypto_path(&e,0).ready);
  for(int g=0;g<3;g++)for(int a=0;a<2;a++) {
    NRuleTotals totals={.ready=true};
    NEvent entry={.seq=1,.group=g,.agent=a,.side=-1,.price=100,.qty=1};
    strcpy(entry.kind,"entry");strcpy(entry.reason,a?N_CRYPTO_TREND_RULE:N_CRYPTO_RESUME_RULE);
    NEvent exit=entry;strcpy(exit.kind,"exit");exit.seq++;exit.price=101;exit.net=-1;
    assert(n_rule_record(&totals,&entry,0)&&n_rule_record(&totals,&exit,entry.seq));
    assert(totals.stats[0][a].net==-1&&!totals.stats[1][a].closed&&!totals.stats[2][a].closed);
  }
}
static void adaptive_history(int g,int agent,int side,NCryptoSetup mode) {
  init();
  if(agent) {
    e.next_owner[g]=1;e.policies[g]=n_baseline(g);
    e.policies[g].threshold=.4;e.policies[g].expires_ms=2000000;
    strcpy(e.policies[g].rationale,"Frozen AI explanation");
  }
  /* The range returns to its starting edge. The strong trend advances
     through the four minutes preceding the breakout. */
  for(int k=0;k<900;k++) {
    double move=mode==N_RANGE_REVERSAL?(k>180&&k<500?.80:0):
      (k<450?-.55:k<=600?-.20:0);
    if(k>840)move=.12*(k-840)/45;
    quote(g,100+side*move,101000+k*1000);
  }
  assert(e.positions[g].asset==-1);
  e.assets[g].flow=.85*side;
  quote(g,100+side*.20,1001000);
  assert(e.positions[g].pending==1&&e.positions[g].owner==agent&&e.pending_setup[g]==mode);
}

static void adaptive_crypto(void) {
  for(int g=0;g<3;g++)for(int agent=0;agent<2;agent++)for(int side=-1;side<=1;side+=2) {
    for(NCryptoSetup mode=N_MOMENTUM;mode<=N_RANGE_REVERSAL;mode++) {
      adaptive_history(g,agent,side,mode);
      json_object *ctx=n_agent_context(&e,g);
      assert(!strcmp(n_string(n_member(ctx,"crypto_path"),side>0?"long_setup":"short_setup"),
                     n_crypto_setup_name(mode)));
      json_object_put(ctx);
      assert(!strcmp(e.events[(e.event_seq-1)%N_EVENTS].reason,n_crypto_setup_name(mode)));
      quote(g,100+side*.205,1001200);
      assert(e.positions[g].qty>0&&e.positions[g].side==side&&e.trend[g].count==901);
      assert(!strcmp(e.crypto_rule_totals[g].entry.reason,N_CRYPTO_ENTRY_RULE));
      if(agent)assert(!strcmp(e.ext.trades[g].policy.rationale,"Frozen AI explanation"));
      else assert(strstr(e.ext.trades[g].policy.rationale,n_crypto_setup_name(mode)));
      assert(n_rule_totals_valid(&e));
    }
    /* The next sample shifts the earlier four-minute boundary onto
       the plateau. A different qualifying setup needs a fresh intent. */
    adaptive_history(g,agent,side,N_MOMENTUM);
    quote(g,100+side*.205,1002000);
    assert(e.positions[g].asset==-1&&!e.stats[g][agent].entries);
    assert(!strcmp(e.events[(e.event_seq-1)%N_EVENTS].reason,"Crypto setup changed before fill"));
    adaptive_history(g,agent,side,N_RANGE_REVERSAL);
    quote(g,100+side*.27,1001200);
    assert(e.positions[g].asset==-1&&!e.stats[g][agent].entries);
    assert(!strcmp(e.events[(e.event_seq-1)%N_EVENTS].reason,"Crypto range lacks reversal room"));
  }
  /* Tiny ranges cannot qualify even with persistent flow. */
  init();
  for(int k=0;k<=910;k++) {
    e.assets[0].flow=.9;
    quote(0,100+.001*(k%10),101000+k*1000);
  }
  NCryptoSetup setup;
  assert(!strcmp(n_crypto_setup(&e,0,1,&e.ext.features[0],NULL,&setup),"60-second range below trading costs"));
  assert(setup==N_WAIT&&e.positions[0].asset==-1);
  n_disconnect(&e,CRYPTO);
  assert(n_crypto_setup(&e,0,1,&e.ext.features[0],NULL,&setup)&&setup==N_WAIT);
}
static void accounting(void) {
  init();history(0,1001000,1);trend(0,1001000,35,100);assert(e.stats[0][0].entries>0);
  assert(e.positions[0].qty>0||e.stats[0][0].closed>0);
  for(int k=0;k<10;k++)quote(0,90,1090000+(uint64_t)k*1000);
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
  for(int k=0;k<200;k++){uint64_t t=101000+k*1000;e.calendar_checked_ms=t;quote(i,k<175?1.95:2,t);n_quote(&e,4,100-k*.02-.001,100-k*.02+.001,100,1000,t,t);}
  assert(e.positions[4].qty>=1&&e.positions[4].asset==i);
  e.market_close_ms=400000;quote(i,2,303000);quote(i,2,304000);
  assert(e.stats[4][0].closed==1);
  for(int k=0;k<40;k++){uint64_t t=305000+k*1000;quote(i,2,t);quote(4,110+k*.02,t);}
  assert(e.stats[4][0].entries==1&&e.stats[4][0].skipped[SESSION_CLOSED]>0);
}
static void ai_and_risk(void) {
  init();NPolicy p={0};json_object *o=json_tokener_parse("{\"weights\":[0.6,0.3,0.1],\"threshold\":0.2,\"rationale\":\"test policy\"}");
  assert(n_policy_validate(o,&p));json_object_put(o);
  o=json_tokener_parse("{\"weights\":[1,1,1],\"threshold\":0.1,\"rationale\":\"invalid\"}");assert(!n_policy_validate(o,&p));json_object_put(o);
  p=(NPolicy){.weights={.6,.3,.1},.threshold=.2,.expires_ms=2000000};e.policies[0]=p;e.next_owner[0]=1;
  history(0,1001000,1);trend(0,1001000,50,100);assert(e.stats[0][1].entries>0&&e.stats[0][0].entries==0);
  e.cash-=500;quote(0,100,1052000);quote(0,100,1053000);assert(e.halted);
  assert(e.positions[0].asset==-1);assert(e.stats[0][1].closed==1);
  trend(0,1054000,50,100);assert(e.stats[0][0].entries==0);
}
static void timeouts(void) {
  init();history(0,1001000,1);trend(0,1001000,24,100);assert(e.positions[0].asset>=0);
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
  assert(e.assets[0].samples==30);assert(e.trend[0].count==1&&e.stats[0][0].entries==0);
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
  history(0,1001000,-1);
  for(int k=0;k<40;k++){uint64_t t=1001000+k*1000;n_quote(&e,0,100-k*.01,100.001-k*.01,1000,10000,t,t);}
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
  init();e.policies[0]=(NPolicy){.weights={.6,.3,.1},.threshold=.2,.expires_ms=2000000,.revision=7};e.next_owner[0]=1;
  history(0,1001000,1);trend(0,1001000,35,100);assert(e.positions[0].qty>0);
  NTradeMeta old=e.ext.trades[0];assert(old.policy.revision==7);
  nr.proposals[0]=(NPolicy){.weights={0,0,1},.threshold=.65,.expires_ms=2000000};
  nr.proposal_exits[0]=(NExitPolicy){600,90,4};nr.proposal_ready[0]=true;n_publish(&e);
  assert(e.policies[0].revision==8&&e.ext.exits[0].min_hold_s==600);
  assert(memcmp(&old.policy,&e.ext.trades[0].policy,sizeof(NPolicy))==0);
  assert(e.ext.trades[0].exits.min_hold_s==600&&e.ext.trades[0].exits.reversal_s==90);
  NPosition *p=&e.positions[0];assert(p->target_bps<150&&p->target_bps>=2*e.ext.trades[0].cost_bps);
  json_object *ctx=n_agent_context(&e,0);assert(json_object_array_length(n_member(ctx,"features"))==3);json_object_put(ctx);
}
static void persistent_exit(void) {
  init();e.market_open_ms=100000;e.market_close_ms=10000000;e.calendar_checked_ms=100000;
  NAsset a={.kind=OPTION,.group=3,.direction=1,.strike=101,.expiry_ms=90000000};strcpy(a.symbol,"SPY261224C00101000");int i=n_contract(&e,&a);
  for(int k=0;k<40;k++){uint64_t t=101000+k*1000;quote(i,2,t);quote(3,100+k*.02,t);}
  NPosition *p=&e.positions[3];assert(p->qty>0);uint64_t start=p->opened_ms+130000;
  /* Establish a falling underlying while holding the option premium flat.
     One neutral feature sample must restart reversal confirmation. */
  for(int k=-30;k<33;k++) {
    uint64_t t=start+k*1000;e.calendar_checked_ms=t;
    quote(3,99-k*.02,t);
    if(k<0)continue;
    if(k==10)memset(e.ext.features[3].features,0,sizeof(e.ext.features[3].features));
    quote(i,2,t);
    if(k==30)assert(p->qty>0&&!p->pending);
  }
  assert(e.stats[3][0].closed==1&&e.ext.performance[3][0].closed==1);
  const NEvent *v=&e.events[(e.event_seq-1)%N_EVENTS];assert(!strcmp(v->reason,"Persistent reversal"));
  json_object *o=n_event_detail(&e,v),*m=n_member(o,"decision");
  assert(n_number(o,"held_ms")>=150000&&n_number(m,"entry_price")>0&&n_number(m,"entry_seq")>0);
  assert(n_number(m,"strategy_version")==3&&n_number(m,"mae_net_bps")<0);json_object_put(o);
}
static void migration_and_sampling(void) {
  init();history(0,1001000,1);trend(0,1001000,35,100);NEngine *copy=malloc(sizeof(*copy));assert(copy);
  e.version=2;assert(n_upgrade(copy,&e,offsetof(NEngine,ext)));
  assert(copy->version==N_CHECKPOINT_VERSION&&copy->cash==e.cash&&copy->positions[0].qty==e.positions[0].qty);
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
static int qqq_pending(int direction,int agent) {
  init();e.market_open_ms=100000;e.market_close_ms=10000000;
  if(agent){e.policies[4]=n_baseline(4);e.policies[4].threshold=.4;e.policies[4].expires_ms=900000;e.next_owner[4]=1;}
  NAsset a={.kind=OPTION,.group=4,.direction=direction,.strike=100,.expiry_ms=90000000};
  strcpy(a.symbol,direction>0?"QQQ261224C00100000":"QQQ261224P00100000");
  int i=n_contract(&e,&a);
  /* AI still qualifies after the shorter v3.1 warmup. */
  for(int k=agent?0:-160;k<40;k++) {
    uint64_t at=301000+k*1000;
    quote(4,100+direction*k*.02,at);
    if(k>=0&&k<39)quote(i,k<20?1.95:2,at);
  }
  e.calendar_checked_ms=340000;quote(i,2,340001);
  assert(e.positions[4].pending==1&&e.positions[4].owner==agent);
  return i;
}
static void qqq_entries(void) {
  /* Both agents still open whole-contract calls and puts on qualifying paths. */
  for(int direction=-1;direction<=1;direction+=2)for(int agent=0;agent<2;agent++) {
    int i=qqq_pending(direction,agent);
    NPolicy frozen=e.ext.trades[4].policy;
    e.ext.features[4].features[0]*=.9;
    double fill_signal=n_signal(&e,4,&frozen);
    quote(i,2,340201);
    assert(e.positions[4].qty>=1&&e.stats[4][agent].entries==1);
    assert(e.positions[4].signal==fill_signal);
    assert(!memcmp(e.ext.trades[4].entry_features,e.ext.features[4].features,sizeof(e.ext.trades[4].entry_features)));
    const NEvent *v=&e.events[(e.event_seq-1)%N_EVENTS];
    assert(!strcmp(v->reason,agent?N_QQQ_ENTRY_RULE:N_QQQ_TREND_RULE));
    /* Hard loss protection still operates without minimum holding time. */
    quote(i,1.6,341000);quote(i,1.6,341201);
    assert(e.stats[4][agent].closed==1&&e.stats[4][agent].net<0);
  }
  /* Same-direction decay must cancel against the frozen threshold, even if AI lowers it. */
  for(int agent=0;agent<2;agent++) {
    int i=qqq_pending(1,agent);
    e.policies[4].threshold=.18;
    e.ext.features[4].features[0]=.1;e.ext.features[4].features[1]=.5;e.ext.features[4].features[2]=0;
    double s=n_signal(&e,4,&e.ext.trades[4].policy);assert(s>0&&s<e.ext.trades[4].policy.threshold);
    quote(i,2,340201);assert(e.positions[4].asset==-1&&e.stats[4][agent].entries==0);
    assert(!strcmp(e.events[(e.event_seq-1)%N_EVENTS].reason,"QQQ score below frozen threshold"));
  }
  int i=qqq_pending(1,0);
  e.ext.features[4].features[0]=1;e.ext.features[4].features[1]=.05;e.ext.features[4].features[2]=1;
  quote(i,2,340201);assert(e.stats[4][0].entries==0&&e.positions[4].asset==-1);
  assert(!strcmp(e.events[(e.event_seq-1)%N_EVENTS].reason,"QQQ direction too noisy"));
  /* An intrasecond reversal can invalidate a setup before sampled features update. */
  i=qqq_pending(1,0);quote(4,99,340050);quote(i,2,340201);
  assert(e.stats[4][0].entries==0&&e.positions[4].asset==-1);
  assert(!strcmp(e.events[(e.event_seq-1)%N_EVENTS].reason,"QQQ setup retracing"));
  i=qqq_pending(1,0);e.halted=true;quote(i,2,340201);
  assert(e.halted&&e.stats[4][0].entries==0);
  /* A one-observation spike on an otherwise flat path is not sustained movement. */
  init();e.market_open_ms=100000;e.market_close_ms=10000000;e.calendar_checked_ms=100000;
  for(int k=0;k<40;k++)quote(4,100,101000+k*1000);
  quote(4,101,141000);assert(n_signal(&e,4,&(NPolicy){.weights={.45,.35,.20}})>.25);
  assert(!strcmp(n_qqq_entry_block(&e,1),"QQQ move not sustained"));
  /* Many packets in a short burst do not satisfy observed-path warmup. */
  init();e.market_open_ms=100000;e.market_close_ms=10000000;e.calendar_checked_ms=100000;
  for(int k=0;k<100;k++)quote(4,100+k*.01,101000+k*10);
  assert(!strcmp(n_qqq_entry_block(&e,1),"QQQ needs observed path warmup"));
  qqq_pending(1,0);n_tick(&e,343000);
  assert(!strcmp(n_qqq_entry_block(&e,1),"QQQ sampled path stale"));
  n_disconnect(&e,1);quote(4,101,343001);
  assert(!strcmp(n_qqq_entry_block(&e,1),"QQQ needs observed path warmup"));
}
static void qqq_trend_decisions(void) {
  for(int side=-1;side<=1;side+=2) {
    int i=qqq_pending(side,0);
    NQQQPath path=n_qqq_path(&e);
    assert(path.ready&&side*path.move180>side*path.move60&&side*path.move60>side*path.move20);
    assert(n_qqq_range(&e,i)>4*n_option_cost(&e,&e.assets[i]));
    uint64_t samples=e.qqq.count;
    quote(4,e.assets[4].mid+side*.005,340050);
    quote(i,2,340201);
    assert(e.qqq.count==samples&&e.positions[4].qty==2);
    NTradeMeta *m=&e.ext.trades[4];
    assert(strstr(m->policy.rationale,"continuation")&&strstr(m->policy.rationale,"premium range/cost"));
    assert(!strstr(e.ext.event_meta[(m->entry_seq-2)%N_EVENTS].policy.rationale,"premium range/cost"));
    assert(!strcmp(e.rule_totals.entry.reason,N_QQQ_TREND_RULE));
    json_object *ctx=n_agent_context(&e,4);
    assert(json_object_get_boolean(n_member(n_member(ctx,"qqq_path"),"ready")));
    json_object_put(ctx);
    /* Premium weakness alone is insufficient. Give the underlying a full
       reversal, with two consecutive adverse five-second moves. */
    for(int k=1;k<=65;k++)quote(4,100+side*(.78+.005*k),340000+k*1000);
    quote(i,1.90,405000);assert(e.positions[4].pending==0);
    for(int k=1;k<=65;k++) {
      e.calendar_checked_ms=405000+k*1000;
      quote(4,100+side*(1.105-.08*k),e.calendar_checked_ms);
    }
    assert(n_qqq_exit(&e,side,-500)&&!n_qqq_exit(&e,side,-1));
    m->policy.revision=1;quote(i,1.9,470001);assert(!e.positions[4].pending);
    m->policy.revision=N_QQQ_REVISION;quote(i,1.9,470002);
    assert(e.positions[4].pending==-1&&!strcmp(e.positions[4].exit_reason,"QQQ momentum reversal"));
    quote(i,1.89,470050);assert(e.positions[4].qty>0);
    quote(i,1.89,470102);assert(!e.positions[4].qty&&n_rule_totals_valid(&e));
    /* Hold the longer path constant while varying the two latest moves. */
    i=qqq_pending(side,0);
    NPolicy p=n_baseline(4);
    double mid=e.assets[4].mid;
    size_t capacity=sizeof(e.qqq.stock)/sizeof(e.qqq.stock[0]);
    NPoint *five=&e.qqq.stock[(e.qqq.count-6)%capacity];
    NPoint *ten=&e.qqq.stock[(e.qqq.count-11)%capacity];
    five->mid=mid-side*.01;
    assert(!strcmp(n_qqq_trend_block(&e,side,&p),"QQQ breakout exhausted"));
    five->mid=mid-side*.20;ten->mid=mid-side*.19;
    assert(!strcmp(n_qqq_trend_block(&e,side,&p),"QQQ waiting for pullback recovery"));
    ten->mid=mid-side*.10;
    assert(!n_qqq_trend_block(&e,side,&p)&&strstr(p.rationale,"pullback recovery"));
    quote(i,2,340201);assert(e.positions[4].qty==2);
    e.ext.trades[4].mfe_bps=1000;
    assert(!n_qqq_exit(&e,side,700));
    five->mid=mid+side*.02;
    assert(!n_qqq_exit(&e,side,800));
    assert(!strcmp(n_qqq_exit(&e,side,700),"QQQ fading momentum"));
    /* Widening option spreads must cancel a queued fill. A volatile
       premium can still trade, but only for one whole contract. */
    i=qqq_pending(side,0);
    n_quote(&e,i,1.96,2.04,20,20,340201,340201);
    assert(!e.positions[4].qty&&!strcmp(e.events[(e.event_seq-1)%N_EVENTS].reason,
           "QQQ premium range below twice cost"));
    i=qqq_pending(side,0);quote(i,1.8,340201);
    assert(e.positions[4].qty==1&&strstr(e.ext.trades[4].policy.rationale,"one-contract cap"));
    n_disconnect(&e,OPTION);assert(!n_qqq_range(&e,i));
    n_disconnect(&e,UNDERLYING);assert(!e.qqq.count&&!n_qqq_path(&e).ready);
    /* Exercise both failed breakout directions with a real stock path. */
    init();e.market_open_ms=100000;e.market_close_ms=10000000;
    for(int k=0;k<181;k++)quote(4,100,101000+k*1000);
    quote(4,100+side*.25,282000);quote(4,100-side*.02,283000);
    assert(!strcmp(n_qqq_trend_block(&e,side,&p),"QQQ failed breakout"));
    quote(4,100,289000);assert(!n_qqq_path(&e).ready);
    /* A short-term breakout against a longer trend must wait. */
    init();e.market_open_ms=100000;e.market_close_ms=10000000;
    for(int k=0;k<=180;k++)quote(4,100+side*(k<100?2-.02*k:.01*(k-100)),101000+k*1000);
    assert(strstr(n_qqq_trend_block(&e,side,&p),"conflicting"));
  }
  /* Same old rule label has different meaning for the two agents. */
  NRuleTotals totals={.ready=true};
  for(int agent=0;agent<2;agent++) {
    NEvent entry={.seq=1+2*agent,.group=4,.agent=agent,.side=1,.price=2,.qty=1};
    strcpy(entry.kind,"entry");strcpy(entry.reason,N_QQQ_ENTRY_RULE);
    NEvent exit=entry;strcpy(exit.kind,"exit");exit.seq++;exit.price=1.8;exit.net=-20;
    assert(n_rule_record(&totals,&entry,0)&&n_rule_record(&totals,&exit,entry.seq));
    assert(totals.stats[agent][agent].net==-20&&!totals.stats[2][agent].closed);
  }
}
static void paper_resume(void) {
  init();assert(!n_resume_paper(&e));
  e.halted=true;e.cash=e.equity=9800;e.max_dd=2.5;
  e.positions[4].asset=5;assert(!n_resume_paper(&e));e.positions[4].asset=-1;
  e.positions[0].pending=1;assert(!n_resume_paper(&e));e.positions[0].pending=0;
  e.positions[3].qty=1;assert(!n_resume_paper(&e));e.positions[3].qty=0;
  e.storage_ok=false;assert(!n_resume_paper(&e));e.storage_ok=true;
  e.cash=0;assert(!n_resume_paper(&e));e.cash=NAN;assert(!n_resume_paper(&e));e.cash=9800;
  e.stats[4][0].net=-100;e.stats[4][0].closed=3;e.ext.performance[4][0]=e.stats[4][0];
  assert(n_resume_paper(&e));assert(!e.halted&&e.peak==9800&&e.equity==9800&&e.cash==9800);
  assert(e.max_dd==2.5&&e.cfg.drawdown_pct==2&&e.cfg.capital==10000);
  assert(e.stats[4][0].net==-100&&e.stats[4][0].closed==3&&e.ext.performance[4][0].net==-100);
  assert(!strcmp(e.events[0].kind,"risk_resume")&&!strcmp(e.events[0].symbol,"PORTFOLIO"));
  assert(e.ext.event_meta[0].strategy_version==0&&!n_resume_paper(&e));
  uint64_t seq=e.event_seq;history(0,1001000,1);trend(0,1001000,35,100);
  assert(e.event_seq>seq&&e.stats[0][0].entries>0); /* normal entry flow resumes */
  e.cash-=300;n_tick(&e,1040000);assert(e.halted); /* the same 2% protection re-arms */
}
static void daily_risk(void) {
  const uint64_t day=86400000;
  init();assert(!n_configure_daily_risk(&e,NAN)&&!n_configure_daily_risk(&e,0)&&!n_configure_daily_risk(&e,10.1));
  e.storage_ok=false;assert(!n_configure_daily_risk(&e,10));e.storage_ok=true;
  assert(n_configure_daily_risk(&e,10)&&n_drawdown_limit(&e)==10);
  assert(e.cfg.drawdown_pct==2&&e.daily_risk.next_reset_ms==day);
  uint64_t seq=e.event_seq;assert(n_configure_daily_risk(&e,10)&&e.event_seq==seq);
  e.cash=9700;n_tick(&e,200000);assert(!e.halted); /* original 2% no longer blocks research */
  e.cash=8999;n_tick(&e,300000);assert(e.halted&&e.max_dd>10);
  double max_dd=e.max_dd;n_tick(&e,day-1);assert(e.halted&&e.event_seq==seq);
  n_tick(&e,day);assert(!e.halted&&e.peak==8999&&e.cash==8999&&e.max_dd==max_dd);
  assert(e.daily_risk.next_reset_ms==2*day&&e.event_seq==seq+1);
  assert(!strcmp(e.events[(e.event_seq-1)%N_EVENTS].kind,"risk_daily_reset"));
  n_tick(&e,day);assert(e.event_seq==seq+1); /* no repeated grants */
  e.cash=8000;n_tick(&e,day+1000);assert(e.halted); /* 10% re-arms on renewed capital */
  e.storage_ok=false;n_tick(&e,2*day);assert(e.halted&&e.daily_risk.next_reset_ms==2*day);
  e.storage_ok=true;n_tick(&e,5*day+1);assert(!e.halted&&e.daily_risk.next_reset_ms==6*day&&e.peak==8000);
  /* Legacy checkpoints migrate without enabling renewals or changing active management. */
  init();history(0,1001000,1);trend(0,1001000,35,100);e.halted=true;e.version=3;
  NEngine *copy=malloc(sizeof(*copy));assert(copy);
  assert(n_upgrade(copy,&e,offsetof(NEngine,daily_risk)));
  assert(copy->version==N_CHECKPOINT_VERSION&&!copy->daily_risk.enabled&&copy->halted);
  assert(copy->cash==e.cash&&copy->positions[0].qty==e.positions[0].qty);
  assert(!memcmp(&copy->ext,&e.ext,sizeof(e.ext)));
  assert(!n_upgrade(copy,&e,offsetof(NEngine,daily_risk)-1));free(copy);
  /* Open positions cannot be forgiven at midnight. New intents wait until flat. */
  init();history(0,1001000,1);trend(0,1001000,35,100);assert(e.positions[0].qty>0);
  NPosition before=e.positions[0];double peak=e.peak;
  assert(n_configure_daily_risk(&e,10));assert(!memcmp(&before,&e.positions[0],sizeof(before))&&e.peak==peak);
  n_tick(&e,day);assert(n_daily_risk_pending(&e));
  trend(1,day+1000,35,100);assert(e.stats[1][0].entries==0);
  assert(!strcmp(e.stats[1][0].reason,"Daily renewal waiting for flat account"));
  quote(0,100,day+36000);quote(0,100,day+37000); /* expired holding time closes original position */
  assert(e.stats[0][0].closed==1&&!n_daily_risk_pending(&e));
  history(1,day+938000,1);trend(1,day+938000,35,100);assert(e.stats[1][0].entries>0);
  /* Queued entries crossing midnight are cancelled before renewal, never filled. */
  /* Build a deterministic pending intent explicitly to isolate the boundary. */
  init();e.now_ms=day-1000;assert(n_configure_daily_risk(&e,10));
  e.positions[0]=(NPosition){.asset=0,.owner=0,.pending=1,.side=1,.intent_ms=day-1000,.due_ms=day-900};
  quote(0,100,day);assert(e.stats[0][0].entries==0&&e.positions[0].asset==-1&&!n_daily_risk_pending(&e));
  init();assert(n_configure_daily_risk(&e,10));e.cash=0;e.halted=true;n_tick(&e,day);
  assert(e.halted&&n_daily_risk_pending(&e));
}
static void entry_feedback(void) {
  int i=qqq_pending(1,1);quote(i,2,340201);
  uint64_t entry_seq=e.ext.trades[4].entry_seq;NEvent *entry=&e.events[(entry_seq-1)%N_EVENTS];
  json_object *ctx=n_agent_context(&e,4),*position=n_member(ctx,"open_position_policy");
  assert(!strcmp(n_string(position,"symbol"),e.assets[i].symbol)&&n_number(position,"option_direction")==1);
  assert(n_number(position,"unrealized_net")<0&&json_object_get_boolean(n_member(position,"mark_fresh")));
  assert(!strcmp(n_string(position,"entry_rule"),N_QQQ_ENTRY_RULE));json_object_put(ctx);
  quote(i,2.5,341000);quote(i,2.5,341201);assert(e.stats[4][1].closed==1&&e.stats[4][1].net>0);
  NStats stats;uint64_t unmatched;n_entry_rule_stats(&e,4,1,N_QQQ_ENTRY_RULE,&stats,&unmatched);
  assert(stats.closed==1&&stats.wins==1&&stats.entries==1&&unmatched==0);
  assert(fabs(stats.net-e.stats[4][1].net)<1e-9&&fabs(stats.fees-e.stats[4][1].fees)<1e-9);
  NEvent *exit=&e.events[(e.event_seq-1)%N_EVENTS];assert(!strcmp(n_entry_rule(&e,exit),N_QQQ_ENTRY_RULE));
  strcpy(entry->reason,"Next-quote paper fill");
  n_entry_rule_stats(&e,4,1,N_QQQ_ENTRY_RULE,&stats,&unmatched);assert(stats.closed==0&&unmatched==0);
  n_entry_rule_stats(&e,4,1,"Next-quote paper fill",&stats,&unmatched);assert(stats.closed==1);
  ctx=n_agent_context(&e,4);json_object *agents=n_member(ctx,"performance"),*ai=json_object_array_get_idx(agents,1);
  /* Durable feedback is unaffected by rewriting or evicting the recent ring. */
  assert(n_number(n_member(ai,"entry_rule_performance"),"closed")==1);
  assert(n_number(n_member(ai,"earlier_entry_rule_performance"),"closed")==0);json_object_put(ctx);
  entry->agent=0;n_entry_rule_stats(&e,4,1,N_QQQ_ENTRY_RULE,&stats,&unmatched);assert(unmatched==1&&stats.closed==0);
  entry->agent=1;strcpy(entry->reason,N_QQQ_ENTRY_RULE);
  /* An exit can remain in the ring after its entry is evicted. Do not relabel it. */
  NEvent old_exit=*exit;NTradeMeta old_meta=e.ext.event_meta[(exit->seq-1)%N_EVENTS];
  memset(e.events,0,sizeof(e.events));memset(e.ext.event_meta,0,sizeof(e.ext.event_meta));
  e.event_seq=entry_seq+N_EVENTS+1;old_exit.seq=e.event_seq;
  e.events[(e.event_seq-1)%N_EVENTS]=old_exit;e.ext.event_meta[(e.event_seq-1)%N_EVENTS]=old_meta;
  n_entry_rule_stats(&e,4,1,N_QQQ_ENTRY_RULE,&stats,&unmatched);assert(stats.closed==0&&unmatched==1);
  json_object *detail=n_event_detail(&e,&e.events[(e.event_seq-1)%N_EVENTS]);
  assert(!json_object_get_boolean(n_member(detail,"entry_rule_matched")));json_object_put(detail);
  n_rule_stats(&e,4,1,N_QQQ_ENTRY_RULE,&stats);assert(stats.closed==1&&stats.wins==1);
}
static int spy_pending(int direction,int agent) {
  init();e.market_open_ms=100000;e.market_close_ms=10000000;e.calendar_checked_ms=100000;
  if(agent){e.policies[3]=n_baseline(3);e.policies[3].threshold=.4;e.policies[3].expires_ms=900000;e.next_owner[3]=1;}
  for(int k=0;k<40;k++)quote(3,100+direction*k*.02,101000+k*1000);
  NAsset a={.kind=OPTION,.group=3,.direction=direction,.strike=100,.expiry_ms=90000000};
  strcpy(a.symbol,direction>0?"SPY261224C00100000":"SPY261224P00100000");
  int i=n_contract(&e,&a);quote(i,2,140000);
  assert(e.positions[3].pending==1&&e.positions[3].owner==agent);return i;
}
static void spy_fill_revalidation(void) {
  for(int direction=-1;direction<=1;direction+=2)for(int agent=0;agent<2;agent++) {
    int i=spy_pending(direction,agent);uint64_t intent=e.event_seq;
    NEvent before=e.events[(intent-1)%N_EVENTS];NTradeMeta meta=e.ext.event_meta[(intent-1)%N_EVENTS];
    for(int k=0;k<3;k++)e.ext.features[3].features[k]=direction*.8;
    double expected[3];
    double actual=n_decision_score(3,agent,&e.ext.trades[3].policy,&e.ext.features[3],expected);
    quote(i,2,140201);
    assert(e.positions[3].qty>=1&&e.positions[3].signal==actual);
    assert(!memcmp(e.ext.trades[3].entry_features,expected,sizeof(meta.entry_features)));
    assert(!memcmp(&before,&e.events[(intent-1)%N_EVENTS],sizeof(before)));
    assert(!memcmp(&meta,&e.ext.event_meta[(intent-1)%N_EVENTS],sizeof(meta)));
    assert(e.events[(e.ext.trades[3].entry_seq-1)%N_EVENTS].signal==actual);
    assert(n_rule_totals_valid(&e)&&e.spy_rule_totals.open&&!e.rule_totals.open);
    const char *rule=agent?N_SPY_RECHECK_RULE:N_SPY_ENTRY_RULE;
    assert(!strcmp(e.spy_rule_totals.entry.reason,rule));
    /* Open fills are entries, never wins. Exercise both profit and loss. */
    NStats stats;n_rule_stats(&e,3,agent,rule,&stats);
    assert(stats.entries==1&&!stats.closed&&!stats.wins);
    double mark=direction>0?2.5:1.5;
    quote(i,mark,141000);quote(i,mark,141201);
    assert(n_rule_totals_valid(&e)&&!e.spy_rule_totals.open);
    json_object *ctx=n_agent_context(&e,3);
    json_object *a=json_object_array_get_idx(n_member(ctx,"performance"),agent);
    json_object *current=n_member(a,"entry_rule_performance");
    assert(!strcmp(n_string(current,"entry_rule"),rule));
    assert(n_number(current,"closed")==1&&n_number(current,"wins")==(direction>0));
    assert(fabs(n_number(current,"net")-e.stats[3][agent].net)<1e-8);
    assert(n_number(n_member(a,"earlier_entry_rule_performance"),"closed")==0);
    json_object_put(ctx);
    for(int scenario=0;scenario<3;scenario++) {
      i=spy_pending(direction,agent);e.policies[3].threshold=.18;
      /* Same-direction subthreshold, zero, and opposite direction all cancel. */
      for(int k=0;k<3;k++)e.ext.features[3].features[k]=direction*(scenario==0?.1:scenario==1?0:-.8);
      double cash=e.cash;quote(i,2,140201);
      assert(e.positions[3].asset==-1&&e.stats[3][agent].entries==0&&e.cash==cash);
      assert(n_rule_totals_valid(&e)&&!e.spy_rule_totals.stats[1][agent].entries);
      assert(!strcmp(e.events[(e.event_seq-1)%N_EVENTS].reason,"SPY score below frozen threshold"));
    }
  }
}
static void spy_directional(void) {
  for(int side=-1;side<=1;side+=2) {
    /* A falling path above VWAP (or rising path below) used to qualify
       on absolute efficiency alone. Exercise the actual indicator pipeline. */
    init();e.market_open_ms=100000;e.market_close_ms=10000000;e.calendar_checked_ms=100000;
    quote(3,100,101000);n_trade(&e,3,100,100,101000);
    for(int k=1;k<=80;k++)quote(3,100+side*(3-k*.02),101000+k*1000);
    NFeatures *f=&e.ext.features[3];
    assert(f->features[0]*side>.9&&f->efficiency*side<0);
    NPolicy policy=n_baseline(3);
    assert(fabs(e.stats[3][0].signal)<.25&&n_signal(&e,3,&policy)==e.stats[3][0].signal);
    double values[3];f->features[1]=side*.9;
    n_spy_indicators(f,values);assert(!values[0]&&!values[1]);
    spy_pending(side,0);
    f->features[1]=side*.9;n_spy_indicators(f,values);
    assert(values[0]*side>0&&values[1]*side>.8);
    f->anchor=100+side*2;n_spy_indicators(f,values);assert(!values[1]);
    /* A new underlying quote between samples invalidates a pending fill.
       Preview cannot advance history or overwrite the original intent. */
    int i=spy_pending(side,0);NFeatures saved=*f;
    quote(3,100-side,140050);quote(i,2,140201);
    assert(!e.stats[3][0].entries&&e.positions[3].asset==-1&&!memcmp(f,&saved,sizeof(saved)));
    i=spy_pending(side,0);quote(3,100-side,140000);quote(i,2,140201);
    assert(!e.stats[3][0].entries);
    i=spy_pending(side,0);quote(i,2,142001);
    assert(!e.stats[3][0].entries&&!strcmp(e.events[(e.event_seq-1)%N_EVENTS].reason,"SPY sampled path stale"));
    i=spy_pending(side,0);
    quote(3,100+side,146000);
    assert(n_spy_entry_block(&e,side,f,values,&policy));
    quote(i,2,146201);assert(!e.stats[3][0].entries);
    /* An aligned fill takes the refreshed score and leaves the sample intact. */
    i=spy_pending(side,0);saved=*f;
    quote(3,100+side*.72,140050);quote(i,2,140201);
    assert(e.positions[3].qty>0&&!memcmp(f,&saved,sizeof(saved)));
    assert(e.ext.trades[3].entry_features[0]!=saved.features[0]);
    assert(e.positions[3].signal==n_score_values(e.ext.trades[3].entry_features,&e.ext.trades[3].policy));
  }
}
static void spy_path_decisions(void) {
  for(int side=-1;side<=1;side+=2) {
    int i=spy_pending(side,0);
    NFeatures *f=&e.ext.features[3];NSpyPath path=n_spy_path(f);
    assert(path.ready&&fabs(path.trend-side)<1e-8&&path.momentum*side>1&&path.location==side);
    NPolicy policy=n_baseline(3);
    double reclaim[]={0,.9*side,.1*side};
    assert(!n_spy_entry_block(&e,side,f,reclaim,&policy));
    assert(strstr(policy.rationale,"Anchor reclaim"));
    NAsset *a=&e.assets[3];double bid=a->bid,ask=a->ask;
    a->bid=a->mid-.2;a->ask=a->mid+.2;
    assert(strstr(n_spy_entry_block(&e,side,f,reclaim,&policy),"below spread"));
    a->bid=bid;a->ask=ask;
    quote(i,2,140201);
    assert(strstr(e.ext.trades[3].policy.rationale,"Trend continuation"));
    assert(strstr(e.ext.event_meta[(e.event_seq-1)%N_EVENTS].policy.rationale,"signed R2"));
    /* A complete adverse path with a real premium loss may exit before
       the one-minute timeout. A stale signal may not. */
    for(int k=1;k<=21;k++) {
      uint64_t t=140000+k*1000;
      quote(3,100+side*(.78-.02*k),t);
      if(k==20){quote(i,1.92,t);assert(!e.positions[3].pending);}
    }
    path=n_spy_path(f);
    assert(path.trend*side<-.99&&path.momentum*side<-1&&path.location*side<-.99);
    assert(n_spy_invalidated(&e,side)&&!n_spy_invalidated(&e,-side));
    quote(i,2.01,161001);assert(!e.positions[3].pending);
    quote(i,1.92,163001);assert(!e.positions[3].pending);
    quote(3,100+side*.30,164000);
    quote(i,1.92,164001);assert(e.positions[3].pending==-1);
    assert(!strcmp(e.positions[3].exit_reason,"SPY trend invalidated"));
    quote(i,1.91,164201);assert(e.stats[3][0].closed==1&&n_rule_totals_valid(&e));
  }
  init();e.market_open_ms=100000;e.market_close_ms=10000000;
  for(int k=0;k<150;k++)quote(3,100,101000+k*1000);
  NSpyPath flat=n_spy_path(&e.ext.features[3]);
  assert(flat.ready&&!flat.trend&&!flat.location&&!flat.momentum);
  quote(3,102,256000);assert(!n_spy_path(&e.ext.features[3]).ready);
}
static void spy_follow_through(void) {
  for(int side=-1;side<=1;side+=2) {
    int i=spy_pending(side,0);quote(i,2,140201);
    NPosition *p=&e.positions[3];uint64_t at=p->opened_ms+N_SPY_FOLLOW_MS;
    quote(i,1.92,at-1);assert(!p->pending);
    quote(i,1.92,at);assert(p->pending==-1&&!strcmp(p->exit_reason,"SPY no follow-through"));
    quote(i,1.92,at+99);assert(p->qty>0);
    n_quote(&e,i,1.89,1.91,0,1,at+100,at+100);assert(p->qty>0);
    quote(i,1.9,at+200);assert(!p->qty&&e.stats[3][0].net<0&&n_rule_totals_valid(&e));
    /* Do not apply the new exit to AI, existing positions, profitable
       positions or a previously armed trade. Stops still take precedence. */
    for(int mode=0;mode<4;mode++) {
      i=spy_pending(side,mode==0);quote(i,2,140201);
      if(mode==1)e.ext.trades[3].policy.revision=1;
      if(mode==2)quote(i,2.10,141000);
      quote(i,mode==3?2.01:1.92,at);assert(!p->pending&&p->qty>0);
      quote(i,1.6,at+100);assert(p->pending==-1&&!strcmp(p->exit_reason,"Protective stop"));
    }
  }
  NRuleTotals totals={.ready=true};
  for(int agent=0;agent<2;agent++) {
    NEvent entry={.group=3,.agent=agent,.seq=1+2*agent,.side=1,.price=2,.qty=1};
    strcpy(entry.kind,"entry");strcpy(entry.reason,N_SPY_RECHECK_RULE);
    NEvent exit=entry;strcpy(exit.kind,"exit");exit.seq++;exit.price=1.8;exit.net=-20;
    assert(n_rule_record(&totals,&entry,0)&&n_rule_record(&totals,&exit,entry.seq));
    assert(totals.stats[agent][agent].net==-20&&!totals.stats[2][agent].closed);
  }
}
static void durable_rule_totals(void) {
  int i=qqq_pending(1,1);quote(i,2,340201);assert(e.rule_totals.open&&n_rule_totals_valid(&e));
  uint64_t seq=e.ext.trades[4].entry_seq;
  for(int k=0;k<N_EVENTS+5;k++)n_event(&e,0,0,0,"ai_policy","ring rollover",0,0,0,0,0,0);
  assert(e.event_seq-seq>N_EVENTS);
  json_object *ctx=n_agent_context(&e,4);
  assert(!strcmp(n_string(n_member(ctx,"open_position_policy"),"entry_rule"),N_QQQ_ENTRY_RULE));json_object_put(ctx);
  quote(i,2.5,341000);quote(i,2.5,341201);
  assert(e.stats[4][1].closed==1&&n_rule_totals_valid(&e));
  NStats s;n_rule_stats(&e,4,1,N_QQQ_ENTRY_RULE,&s);assert(s.closed==1&&s.entries==1);
  assert(fabs(s.net-e.stats[4][1].net)<1e-9);
  NEngine *copy=malloc(sizeof(*copy));assert(copy&&n_upgrade(copy,&e,N_CHECKPOINT_BYTES));
  assert(!copy->spy_rule_totals.ready&&!memcmp(&copy->rule_totals,&e.rule_totals,sizeof(e.rule_totals)));
  assert(!n_upgrade(copy,&e,N_CHECKPOINT_BYTES-1)&&!n_upgrade(copy,&e,sizeof(e)));
  e.version=4;assert(n_configure_daily_risk(&e,10));
  assert(n_upgrade(copy,&e,offsetof(NEngine,rule_totals))&&copy->version==5&&!copy->rule_totals.ready);
  assert(!memcmp(&copy->daily_risk,&e.daily_risk,sizeof(e.daily_risk))&&copy->cash==e.cash);
  assert(!n_upgrade(copy,&e,offsetof(NEngine,rule_totals)-1));free(copy);
  NRuleTotals totals={.ready=true};NEvent entry={.seq=1,.group=4,.agent=0,.side=1,.price=2,.qty=1,.fee=.1};
  strcpy(entry.symbol,"QQQ261224C00100000");strcpy(entry.kind,"entry");strcpy(entry.reason,"Next-quote paper fill");
  assert(n_rule_record(&totals,&entry,1));NRuleTotals before=totals;
  assert(!n_rule_record(&totals,&entry,1)&&!memcmp(&before,&totals,sizeof(totals)));
  NEvent exit=entry;exit.seq=2;strcpy(exit.kind,"exit");exit.price=1.5;exit.net=-50.2;
  assert(!n_rule_record(&totals,&exit,99));exit.agent=1;assert(!n_rule_record(&totals,&exit,1));exit.agent=0;
  exit.net=1;assert(!n_rule_record(&totals,&exit,1));assert(!memcmp(&before,&totals,sizeof(totals)));
  exit.net=-50.2;assert(n_rule_record(&totals,&exit,1));assert(totals.stats[0][0].closed==1&&totals.stats[1][0].closed==0);
  entry.seq=3;strcpy(entry.reason,"Unrecognized historical rule");assert(n_rule_record(&totals,&entry,3));
  exit.seq=4;assert(n_rule_record(&totals,&exit,3)&&totals.stats[2][0].closed==1);
  init();e.positions[4].side=1;
  n_event(&e,4,0,4,"exit","invalid unmatched execution",2,1,0,.1,0,0);
  assert(!e.storage_ok&&!e.rule_totals.ready&&atomic_load(&nr.storage_failed));
  atomic_store(&nr.storage_failed,false);
}
static void contract_horizons(void) {
  const uint64_t now=100000,day=86400000;
  for(int g=3;g<=4;g++) {
    NContractSelection selection;n_selection_init(&selection);
    for(int direction=-1;direction<=1;direction+=2)for(int d=7;d>=1;d--)for(int strike=102;strike>=99;strike--) {
      NAsset a={.kind=OPTION,.group=g,.direction=direction,.strike=100+(strike-100)*.1,.expiry_ms=now+d*day,.eligible=true};
      snprintf(a.symbol,sizeof(a.symbol),"%.3s-%c-%c-%c",n_groups[g],'0'+d,'A'+strike-99,direction>0?'C':'P');
      n_selection_add(&selection,&a,100,now);n_selection_add(&selection,&a,100,now); /* pagination duplicates */
    }
    NAsset out[8];unsigned count=n_selection_finish(&selection,out);assert(count==8);
    for(int direction=-1;direction<=1;direction+=2) {
      int near=0,target=0;
      for(unsigned j=0;j<count;j++)if(out[j].direction==direction) {
        near+=out[j].expiry_ms==now+day;target+=out[j].expiry_ms==now+(g==3?3:4)*day;
      }
      assert(near==2&&target==2);
    }
    for(unsigned j=0;j<count;j++)for(unsigned k=0;k<j;k++)assert(strcmp(out[j].symbol,out[k].symbol));
    n_selection_init(&selection);
    NAsset a={.kind=OPTION,.group=g,.direction=1,.strike=100,.expiry_ms=now+day,.eligible=true};strcpy(a.symbol,"one-contract");
    n_selection_add(&selection,&a,100,now);assert(n_selection_finish(&selection,out)==1);
    a.expiry_ms=now;n_selection_add(&selection,&a,100,now);assert(n_selection_finish(&selection,out)==1);
  }
}
int main(void){accounting();independent();validity();options();puts_and_session();ai_and_risk();timeouts();paper_resume();daily_risk();entry_feedback();
  selective_crypto();crypto_resumption();adaptive_crypto();spy_fill_revalidation();spy_directional();spy_path_decisions();spy_follow_through();durable_rule_totals();contract_horizons();
  sparse_liquidity();futures_short_and_funding();kraken_routing();policy_freeze();persistent_exit();migration_and_sampling();qqq_entries();qqq_trend_decisions();
  json_object *o=n_json(&e);assert(o);json_object_put(o);puts("NOVA: accounting, costs, losses, independent SPY/QQQ policies, whole contracts, puts, sessions, AI validation, drawdown, freshness and reconnect tests passed");return 0;}
