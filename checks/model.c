#include "desk.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#define T (490000*HOUR)
static void eq(double a,double b){
    if(!(fabs(a-b)<1e-7)) fprintf(stderr,"expected %.10f got %.10f\n",b,a);
    assert(fabs(a-b)<1e-7);
}
static Desk fresh(void){
    Desk d;
    reset(&d,defaults(),T);
    d.connected=d.online=true;
    for(int i=0;i<NPAIR;i++){
        Pair *p=d.pairs+i;
        p->contract=(Instrument){.tick=.01,.lot=.001,.multiplier=1,.max_units=1000,
            .count=2,.bands={{0,.01,.005},{2000,.1,.05}},.received=T,.enabled=true};
        p->book=(Depth){.nb=1,.na=1,.synced=true};
    }
    return d;
}
static void update(Desk *d,Time t,double price,int dir){
    d->now=t;
    Pair *p=d->pairs;
    p->book.bid[0]=(Level){price-.01,dir>0?800:200};
    p->book.ask[0]=(Level){price+.01,dir>0?200:800};
    p->book.stamp=t;
    reference(d,0,(Reference){t,(t/HOUR+1)*HOUR,price,.01,.0001,100,false});
    flow_tick(p,t,dir);
    evaluate(d,t);
}
static void trend(int side){
    Desk d=fresh();
    Pair *p=d.pairs;
    d.cfg.deposit=d.wallet=d.high=200;
    for(int k=0;k<=60;k++) update(&d,T+k*1000,100+side*k*.01,side);
    assert(p->pos.order==side&&d.fills==0);
    evaluate(&d,T+60200);
    assert(d.fills==0);
    update(&d,T+60300,100+side*.61,side);
    assert(d.fills==1&&p->pos.units*side>0);
    eq(d.wallet,200-p->pos.paid);
    assert(d.initial<=d.balance&&d.exposure<=400);
    eq(d.initial,d.exposure/2);
    eq(p->pos.units/.001,round(p->pos.units/.001));
    double original=p->pos.units,basis=p->pos.basis,paid=p->pos.paid;
    update(&d,T+61000,100+side*1.2,side);
    assert(p->pos.reduce&&p->pos.order==-side);
    p->book.stamp=T+61200;
    p->book.bid[0].units=p->book.ask[0].units=1;
    evaluate(&d,T+61200);
    eq(p->pos.units,original-side*.1);
    assert(d.fills==2&&p->pos.roundtrips==0);
    double first=d.events[(d.seq-1)%AUDIT].price;
    update(&d,T+62000,100+side*1.3,side);
    Entry last=d.events[(d.seq-1)%AUDIT];
    assert(d.fills==3&&p->pos.roundtrips==1&&p->pos.wins==1&&!p->pos.units);
    double gross=side*.1*(first-basis)+(original-side*.1)*(last.price-basis);
    eq(d.equity,200+gross-p->pos.paid+p->pos.funding);
    eq(d.wallet,d.equity);
    eq(p->pos.net,d.wallet-200);
    assert(p->pos.paid>paid&&p->pos.funding*side<0);
    eq(d.initial,0);
}
static void funding(void){
    Desk boundary=fresh();
    update(&boundary,T+HOUR-500,100,1);
    boundary.pairs[0].pos=(Position){.units=1,.basis=100,.opened=T+HOUR-500,.funded_to=T+HOUR-500};
    evaluate(&boundary,T+HOUR+10);
    assert(!boundary.pairs[0].pos.order&&!ready(&boundary,0));
    update(&boundary,T+HOUR+100,100,1);
    assert(ready(&boundary,0)&&!boundary.pairs[0].pos.order&&!boundary.incomplete);
    eq(boundary.pairs[0].pos.funding,-.01*600/HOUR);
    Desk d=fresh();
    Pair *p=d.pairs;
    p->ref=(Reference){T,T+HOUR,100,2,.02,1,false};
    p->pos=(Position){.units=-3,.basis=100,.funded_to=T+HOUR/2};
    d.now=T+HOUR+210;
    reference(&d,0,(Reference){d.now,T+2*HOUR,100,-1,-.01,1,false});
    eq(d.wallet,10003);
    eq(p->pos.accrued,-3*210./HOUR);
    reference(&d,0,p->ref);
    eq(p->pos.accrued,-3*210./HOUR);
    assert(!d.halted);
    d.now=T+3*HOUR+1000;
    reference(&d,0,(Reference){d.now,T+4*HOUR,100,0,0,1,false});
    assert(d.incomplete&&d.halted&&p->pos.missing_ms==HOUR);
}

static void liquidation(void){
    Desk d=fresh();
    update(&d,T,100,1);
    Pair *p=d.pairs;
    p->pos=(Position){.units=-50,.basis=100,.opened=T,.funded_to=T};
    p->ref.mark=290;
    evaluate(&d,T);
    eq(d.balance,500);
    eq(d.maintenance,725);
    assert(d.halted&&d.liquidating&&d.liquidations==1&&p->pos.order==1);
    // After a breach we must still wait for post-latency depth.
    evaluate(&d,T+250);
    assert(!d.fills);
    update(&d,T+500,291,-1);
    assert(d.fills==1&&!p->pos.units&&!d.liquidating&&d.halted);
    eq(p->pos.liquidation_fee,50*d.events[(d.seq-1)%AUDIT].price*.0025);
}
static void market_errors(void){
    Desk d=fresh();
    Pair *p=d.pairs;
    for(int k=0;k<=60;k++) update(&d,T+k*1000,100+k*.01,1);
    assert(p->pos.order==1);
    p->ref.suspended=true;
    evaluate(&d,T+61000);
    assert(!d.fills&&!p->pos.order);
    const char *bad="{\"channel\":\"book\",\"type\":\"snapshot\",\"data\":[{\"symbol\":\"PF_XBTUSD\",\"timestamp\":\"2025-01-01T00:00:00Z\",\"bids\":[{\"price\":10,\"qty\":1}],\"asks\":[{\"price\":11,\"qty\":1}],\"checksum\":5}]}";
    assert(!dispatch(&d,T+62000,bad,strlen(bad)));
    assert(!d.connected&&!d.pairs[0].book.synced);
    d=fresh();
    for(int k=0;k<150;k++) update(&d,T+k*1000,100,1);
    assert(!d.fills);
    for(int k=0;k<400;k++) report(&d,0,"test","event",0,0,0,0);
    Json *snapshot=summary(&d,0);
    assert(json_object_array_length(field(snapshot,"events"))==AUDIT);
    json_object_put(snapshot);
}
static void options(void){
    Json *cat=json_tokener_parse("{\"result\":\"success\",\"instruments\":[{\"type\":\"options\",\"symbol\":\"call1\",\"optionType\":\"call\",\"base\":\"BTC\",\"quote\":\"USD\",\"strikePrice\":100,\"tradeable\":true,\"lastTradingTime\":\"2027-01-01T08:00:00Z\"}]}");
    Json *data=json_tokener_parse("{\"result\":\"success\",\"serverTime\":\"2026-12-19T01:00:00Z\",\"tickers\":[{\"symbol\":\"call1\",\"markPrice\":11,\"indexPrice\":110,\"greeks\":{\"delta\":0.9}},{\"symbol\":\"other\"}]}");
    Time at=instant(word(data,"serverTime"));
    Json *view=options_view(cat,data,at);
    assert(view&&json_object_array_length(field(view,"chain"))==1);
    Json *row=json_object_array_get_idx(field(view,"chain"),0);
    assert(!field(row,"bid")&&!field(row,"iv")&&!field(row,"theta"));
    eq(scalar(row,"delta"),.9);
    assert(!options_view(cat,data,at+100000));
    json_object_put(view);json_object_put(cat);json_object_put(data);
}
int main(void) {
    trend(1);trend(-1);funding();liquidation();market_errors();options();
    puts("Verified long/short fills, margin, funding rollover, liquidation, stale data and analytics");
}
