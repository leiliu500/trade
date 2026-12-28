/* Synthetic records exercise the paper model only. */
#include "research.h"
#include <assert.h>
#include <stdlib.h>

#define T (500000 * R_HOUR)
static const RCosts costs = {.capital=10000,.crypto_size=100,.fee=.0005,.slip=.0002,.option_fee=.10};

static RPerp ticker(uint64_t at, double mark, double rate) {
  RPerp t = {.at=at,.mark=mark,.index=mark,.bid=mark-.01,.ask=mark+.01,
             .bs=100,.as=100,.oi=1000,.sigma=.04,.network_ok=true};
  for (int i=0; i<R_WINDOW; ++i) {
    double r = i==R_WINDOW-1 ? rate : .00001;
    t.rates[i] = (RRate){(at/R_HOUR-(R_WINDOW-1-i))*R_HOUR,r,r*100};
  }
  return t;
}

static RBook initial(int asset) {
  RBook b;
  r_init(&b,asset,costs.capital);
  b.interest_count = 1;
  b.interest[0] = (RInterest){T-R_HOUR,1000};
  return b;
}

static RBook opened(int asset, double rate, json_object *risk) {
  RBook b = initial(asset);
  RPerp t = ticker(T,100,rate);
  t.risk = risk;
  assert(r_perp(&b,&costs,&t));
  assert(b.pending_ms && !b.pos.at);
  assert(!r_perp(&b,&costs,&t)); /* duplicate */
  t.at += 30000;
  assert(r_perp(&b,&costs,&t));
  assert(b.pos.at && !b.pending_ms && b.marked && b.open_net<0);
  return b;
}

static void funding(void) {
  for (int s=-1; s<=1; s+=2) {
    RBook b = opened(BTC,-s*.0002,NULL);
    assert(b.pos.side==s && b.pos.margin*2<=100);
    RPerp t = ticker(T+60000,100,-s*.0002);
    assert(r_perp(&b,&costs,&t));
    assert(fabs(b.pos.funding - .02*b.pos.qty/120)<1e-12);
    t = ticker(T+R_HOUR+30000,100,s*.0001);
    t.rates[R_WINDOW-2].rate = -s*.0002;
    t.rates[R_WINDOW-2].usd = -s*.02;
    assert(r_perp(&b,&costs,&t));
    assert(b.pos.receive==1 && b.pos.pay==0);
    assert(fabs(b.pos.funding-b.pos.qty*(.02*119/120-.01/120))<1e-12);
    t = ticker(T+2*R_HOUR,100,0);
    t.rates[R_WINDOW-2].rate = s*.0001;
    t.rates[R_WINDOW-2].usd = s*.01;
    assert(r_perp(&b,&costs,&t) && b.pos.pay==1);
    t = ticker(T+3*R_HOUR,100,0);
    t.rates[R_WINDOW-2].rate=t.rates[R_WINDOW-2].usd=0;
    assert(r_perp(&b,&costs,&t) && !b.pos.pay && !b.pos.receive && b.uncertain);
  }
  RBook b = initial(BTC);
  RPerp t = ticker(T,100,.0002);
  t.oi=1100;
  assert(r_perp(&b,&costs,&t) && !b.pending_ms && strstr(b.reason,"crowding"));
  t.oi=1000; t.sigma=.25; t.at+=30000;
  assert(r_perp(&b,&costs,&t) && !b.pending_ms && strstr(b.reason,"volatility"));
  t=ticker(T+60000,100,0);
  assert(r_perp(&b,&costs,&t) && !b.pending_ms);
  t.at+=30000; t.rates[1].at++;
  assert(!r_perp(&b,&costs,&t));
  t=ticker(T+90000,100,.006);
  assert(!r_perp(&b,&costs,&t));
  t=ticker(T+90000,100,.0002); t.mark=NAN;
  assert(!r_perp(&b,&costs,&t));
  b=opened(BTC,.0002,NULL);
  t=ticker(T+60000,100,.0002); t.index=99;
  assert(r_perp(&b,&costs,&t) && strstr(b.pos.exit,"Basis drag"));
  double entry=b.pos.fill, qty=b.pos.qty;
  t=ticker(T+90000,109,.0002);
  assert(r_perp(&b,&costs,&t) && !b.pos.at && b.results.closed==1);
  assert(fabs(b.results.gross-(entry-109.01*(1+costs.slip))*qty)<1e-10);
  assert(fabs(b.results.gross-b.results.fees+b.results.funding-b.results.net)<1e-10);
}

static void ether(void) {
  RBook b = initial(ETH);
  RPerp t = ticker(T,100,.0002);
  assert(r_perp(&b,&costs,&t) && !b.pending_ms && strstr(b.reason,"liquidation"));
  json_object *risk = json_tokener_parse("{\"upgrade\":false,\"shelves\":[{\"price\":100,\"usd\":9000},"
      "{\"price\":103,\"usd\":3000},{\"price\":106,\"usd\":9000}]}");
  json_object_object_add(risk,"at",json_object_new_int64(T));
  b=opened(ETH,.0002,risk);
  assert(b.pos.reduced && b.pos.qty<.38);
  t.risk=risk; t.index=100.3; t.at=T+60000;
  assert(r_perp(&b,&costs,&t) && !b.pos.exit[0]);
  t.at+=30000;
  assert(r_perp(&b,&costs,&t) && strstr(b.pos.exit,"disagreement"));
  b=opened(ETH,.0002,risk);
  json_object_object_add(risk,"upgrade",json_object_new_boolean(true));
  t.index=100;
  assert(r_perp(&b,&costs,&t) && strstr(b.pos.exit,"upgrade"));
  t.at+=30000;
  assert(r_perp(&b,&costs,&t) && b.results.closed==1);
  json_object_put(risk);
}

static void solana(void) {
  assert(r_headroom(1,100,95,80)==4 && r_headroom(-1,100,110,108)==0);
  assert(r_headroom(1,100,100,80)==0);
  RBook b=initial(SOL);
  RPerp t=ticker(T,100,.0002); t.network_ok=false;
  assert(r_perp(&b,&costs,&t) && !b.pending_ms);
  b=opened(SOL,.0002,NULL);
  double margin=b.pos.margin;
  t=ticker(T+60000,105,.0002);
  assert(r_perp(&b,&costs,&t) && b.pos.partial);
  t.at+=30000;
  assert(r_perp(&b,&costs,&t) && b.pos.reduced && !b.results.closed);
  assert(fabs(b.pos.margin - margin*b.pos.qty/b.pos.size)<1e-10);
  RStats done=b.pos.realized;
  double loss=done.gross-done.fees+done.funding-b.pos.margin;
  t=ticker(T+120000,165,.0002);
  assert(r_perp(&b,&costs,&t) && !b.pos.at && b.results.closed==1);
  assert(strstr(b.reason,"Liquidation") && fabs(b.results.net-loss)<1e-10);
  b=opened(SOL,.0002,NULL);
  t=ticker(T+60000,100,.0002); t.network_ok=false;
  assert(r_perp(&b,&costs,&t) && strstr(b.pos.exit,"Network"));
  r_mark(&b,&costs,-1100);
  assert(b.halted);
}

static void leg(RChain *q, int days, bool put, int strike, double delta, double price,
                double iv, double scale) {
  ROption *o=&q->quotes[q->count++];
  *o=(ROption){.at=q->at, .day=q->at/R_DAY+days, .strike=strike, .delta=delta,
               .put=put, .bid=price-.01, .ask=price+.01, .bs=20, .as=20,
               .iv=iv, .gamma=.002*scale, .theta=-.01*scale, .vega=2*scale};
  snprintf(o->symbol,sizeof(o->symbol),"%d-%c-%d",days,put?'P':'C',strike);
}

static RChain chain(ROption *data, int asset, uint64_t at, bool profit) {
  RChain q = {.at=at, .entry_ok=true, .quotes=data};
  int days[]={5,7,9,12,15};
  double price=profit?.54:.7;
  for (int i=0; i<5; ++i) {
    int d=days[i];
    leg(&q,d,true,100,-.5,4,.2,1);
    leg(&q,d,true,95,-.17,price,.24,1);
    leg(&q,d,true,asset==SPY?94:93,-.09,.5,.24,.5);
    if (asset==QQQ) {
      leg(&q,d,false,106,.13,price,.22,1);
      leg(&q,d,false,108,.07,.5,.21,.5);
    }
  }
  return q;
}

static RBook open_options(int asset) {
  ROption data[25];
  RBook b=initial(asset);
  RChain q=chain(data,asset,T,false);
  assert(r_options(&b,&costs,&q) && b.pending_ms);
  q.at+=30000;
  assert(r_options(&b,&costs,&q) && b.pending_ms && !b.pos.at); /* stale legs */
  q=chain(data,asset,T+60000,false);
  assert(r_options(&b,&costs,&q) && b.pos.at && b.marked && b.open_net<0);
  return b;
}

static void spreads(void) {
  ROption data[25];
  for (int asset=SPY; asset<=QQQ; ++asset) {
    RBook b=open_options(asset);
    assert(b.pos.basket.count==(asset==SPY?1:3));
    double size=b.pos.size;
    RChain q=chain(data,asset,T+90000,true);
    assert(r_options(&b,&costs,&q) && strstr(b.pos.exit,"Profit captured"));
    q.at+=30000;
    assert(r_options(&b,&costs,&q) && b.pos.at);
    q=chain(data,asset,T+150000,true);
    assert(r_options(&b,&costs,&q) && !b.pos.at && b.results.wins==1);
    assert(fabs(b.results.fees-.2*size*(asset==SPY?2:12))<1e-10);
    assert(fabs(b.results.gross-b.results.fees-b.results.net)<1e-10);
  }
  RBook b=open_options(QQQ);
  RChain q=chain(data,QQQ,T+90000,false);
  data[5].iv=.30;
  assert(r_options(&b,&costs,&q) && strstr(b.pos.exit,"Event IV"));
  b=initial(QQQ);
  assert(r_options(&b,&costs,&q) && !b.pending_ms); /* only two eligible tenors */
  b=open_options(SPY);
  q=chain(data,SPY,T+90000,false);
  data[5].at=0;
  assert(r_options(&b,&costs,&q) && !b.marked && b.pos.at && !b.results.closed);
  q=chain(data,SPY,T+120000,false);
  data[4].delta=-.5;
  assert(r_options(&b,&costs,&q) && strstr(b.pos.exit,"delta"));
}

static json_object *state(void) {
  json_object *o=json_tokener_parse("{\"ledger\":\"nova_perp_v2\",\"capital\":10000,\"crypto_size\":100,"
      "\"storage_ok\":true,\"crypto_fee_bps\":5,\"slippage_bps\":2,\"option_fee_per_contract\":0.1}");
  json_object_object_add(o,"now_ms",json_object_new_int64(T));
  json_object *groups=json_object_new_array();
  for (int i=0; i<N_GROUPS; ++i) {
    json_object *g=json_object_new_object(), *agents=json_object_new_array();
    json_object_object_add(g,"asset",json_object_new_string(n_groups[i]));
    for (int j=0; j<2; ++j) {
      json_object *a=json_tokener_parse("{\"closed\":10,\"wins\":4,\"net\":4,\"gross\":5.1,\"funding\":0.1,"
          "\"entry_rule_performance\":{\"history_complete\":true}}");
      json_object_object_add(a,"agent",json_object_new_int(j));
      json_object_array_add(agents,a);
    }
    json_object_object_add(g,"performance",agents);
    json_object_array_add(groups,g);
  }
  json_object_object_add(o,"groups",groups);
  return o;
}

static void ledger(void) {
  sqlite3 *db=NULL;
  assert(sqlite3_open(":memory:",&db)==SQLITE_OK);
  RRun run={0}, copy={0};
  assert(r_restore(db,&run) && !run.start);
  json_object *s=state();
  assert(r_baseline(&run,s,T));
  run.books[BTC]=opened(BTC,.0002,NULL);
  run.books[SPY]=open_options(SPY);
  r_close(&run.books[BTC],&costs,"Test close",(RStats){.gross=4,.fees=1});
  json_object *report=r_report(&run);
  assert(!n_member(n_member(n_member(report,"assets"),"BTC"),"difference"));
  json_object_put(report);
  json_object *group=json_object_array_get_idx(n_member(s,"groups"),BTC);
  json_object *a=json_object_array_get_idx(n_member(group,"performance"),1);
  json_object_object_add(a,"closed",json_object_new_int(11));
  json_object_object_add(a,"wins",json_object_new_int(5));
  json_object_object_add(a,"net",json_object_new_int(6));
  json_object_object_add(a,"gross",json_object_new_double(7.3));
  json_object_object_add(s,"now_ms",json_object_new_int64(T+90000));
  assert(r_baseline(&run,s,T+90000));
  report=r_report(&run);
  json_object *row=n_member(n_member(report,"assets"),"BTC");
  assert(r_number(row,"difference")==1 && n_number(n_member(row,"existing"),"closed")==1);
  assert(fabs(r_number(n_member(row,"existing"),"fees")-.2)<1e-9);
  assert(n_number(n_member(row,"lifetime"),"closed")==21);
  json_object_put(report);
  assert(r_save(db,&run) && r_save(db,&run) && r_restore(db,&copy));
  assert(!memcmp(&copy,&run,sizeof(run)));
  assert(!r_baseline(&run,s,T+90000));
  json_object_object_add(s,"now_ms",json_object_new_int64(T+91000));
  json_object_object_add(a,"closed",json_object_new_int(9));
  assert(!r_baseline(&run,s,T+91000));
  json_object_put(s);
  copy.version=R_VERSION+1;
  assert(r_save(db,&copy) && !r_restore(db,&run));
  sqlite3_close(db);
}

static void adapters(void) {
  json_object *snapshot=json_tokener_parse("{\"greeks\":{\"vega\":0.5,\"theta\":-0.1,\"delta\":0.2,\"gamma\":0.03},"
      "\"impliedVolatility\":0.2,\"latestQuote\":{\"t\":\"2026-12-28T16:00:00.123456789Z\","
      "\"bp\":1,\"ap\":2,\"bs\":5,\"as\":4}}");
  ROption q;
  assert(r_contract("SPY","SPY270115C00500000",snapshot,&q));
  assert(q.at%1000==123 && q.strike==500 && q.vega==50);
  assert(!r_contract("QQQ","SPY270115C00500000",snapshot,&q));
  assert(!r_contract("SPY","SPY270231C00500000",snapshot,&q));
  assert(!r_contract("SPY","SPY270115C00500000",NULL,&q));
  json_object_put(snapshot);
  json_object *rates=json_object_new_array();
  RPerp t={0};
  for (int i=0; i<R_WINDOW; ++i) {
    json_object *v=json_tokener_parse("{\"fundingRate\":0,\"relativeFundingRate\":0}");
    json_object_object_add(v,"timestamp",json_object_new_int64(T-(R_WINDOW-1-i)*R_HOUR));
    json_object_array_add(rates,v);
  }
  assert(r_funding(&t,rates,T));
  assert(!r_funding(&t,rates,T+R_HOUR));
  json_object_put(rates);
}

int main(void) {
  funding();
  ether();
  solana();
  spreads();
  ledger();
  adapters();
  puts("NOVA research: five independent paper strategies, accounting, gates, feeds and restart passed");
  return 0;
}
