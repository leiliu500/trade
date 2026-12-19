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

static void quote(Desk *d,int asset,Time t,double price,double bids,double asks){
    Pair *p=&d->pairs[asset];
    p->book.bid[0]=(Level){price-.01,bids};
    p->book.ask[0]=(Level){price+.01,asks};
    p->book.stamp=t;
    p->book.updates++;
    p->ref=(Reference){t,T+HOUR,price,0,0,100,false};
}
static void liquidity(void){
    Desk d=fresh();
    Pair *p=d.pairs;
    Reading *r=&p->s.current;
    quote(&d,0,T,100,200,200);
    evaluate(&d,T);
    assert(isnan(r->net)&&isnan(r->depletion)&&isnan(r->recovery));
    quote(&d,0,T+1000,100,200,100);
    evaluate(&d,T+1000);
    eq(r->depletion,.5);
    assert(p->s.window.ask.active);
    evaluate(&d,T+1100);
    assert(r->recovery>0&&isnan(r->ask_ms));
    quote(&d,0,T+1250,100,200,180);
    evaluate(&d,T+1250);
    eq(r->ask_ms,250);
    eq(r->recovery,-(1-250./1500));
    quote(&d,0,T+2000,100,50,180);
    evaluate(&d,T+2000);
    eq(r->depletion,-.75);
    for(int k=3;k<=10;k++){
        quote(&d,0,T+1000*k,100,50,180);
        evaluate(&d,T+1000*k);
        if(k==5) eq(r->bid_ms,3000);
    }
    assert(isnan(r->bid_ms)&&isnan(r->recovery));
    // Buy ten units. Half fill at the ask, half at two ticks above.
    quote(&d,0,T+10100,100,200,50);
    p->book.na=2; p->book.ask[1]=(Level){100.03,100};
    evaluate(&d,T+10100);
    eq(r->size,10); eq(r->impact,1); eq(r->buy_bp,1); eq(r->sell_bp,0);
    eq(r->cost,17);
    quote(&d,0,T+10200,100,50,200);
    p->book.na=1; p->book.nb=2;
    p->book.bid[1]=(Level){99.97,100};
    evaluate(&d,T+10200);
    eq(r->impact,-1); eq(r->cost,17);
    p->book.nb=1;
    quote(&d,0,T+10300,100,.001,100);
    evaluate(&d,T+10300);
    assert(!r->size&&isnan(r->impact)&&isnan(r->net));
    disconnect_feed(&d);
    assert(!r->at&&!p->s.window.stamp);
    Json *view=summary(&d,0);
    assert(!field(json_object_array_get_idx(field(view,"markets"),0),"signal"));
    json_object_put(view);
}
static void lead_lag(int leader,int side){
    Desk d=fresh();
    int follower=1-leader;
    Reading *r=&d.pairs[follower].s.current;
    for(int k=0;k<=3;k++){
        Time t=T+1000*k;
        // Today's peer move cannot leak into the earlier impulse.
        quote(&d,leader,t,k==3?99:100+side*.05*k,200,200);
        quote(&d,follower,t,k==3?100+side*.02:100,200,200);
        evaluate(&d,t);
    }
    eq(r->lag,side*8);
    quote(&d,follower,T+3200,100+side*.12,200,200);
    evaluate(&d,T+3200);
    eq(r->lag,0);
    quote(&d,follower,T+3600,100,200,200);
    evaluate(&d,T+3600);
    assert(isnan(r->lag));
}
static void decisions(int side){
    Desk d=fresh();
    Pair *p=d.pairs;
    Reading *r=&p->s.current;
    // A strong earlier impulse followed by five seconds of absorbed flow.
    for(int k=0;k<=60;k++) update(&d,T+k*1000,100+side*fmin(k,55)*.02,side);
    eq(r->absorption,side);
    assert(r->net>0&&!p->pos.order&&!strcmp(r->gate,"Aggressive flow absorbed"));
    assert(d.seq==1&&!strcmp(d.events[0].kind,"Filtered"));
    double projected=r->net;
    evaluate(&d,T+60020);
    assert(d.seq==1);
    // A probe retains its original reading, regardless of intervening books.
    for(int k=61;k<=121;k++) update(&d,T+k*1000,100+side*1.1,side);
    Forecast *f=&p->s.checks[1];
    assert(f->completed==1&&!f->positive&&!f->missed&&f->mean_return<0);
    eq(f->mean_projection,projected);
    Entry *obs=&d.events[(d.seq-1)%AUDIT];
    assert(!strcmp(obs->kind,"Observation")&&obs->signal.at==T+60000);
    eq(obs->signal.net,projected);
    eq(d.equity,d.cfg.deposit);
    Json *view=summary(&d,0);
    Json *first=field(json_object_array_get_idx(field(view,"events"),0),"signal");
    eq(scalar(first,"net_bp"),projected);
    assert(!field(first,"peer_gap_bp"));
    Json *check=json_object_array_get_idx(field(view,"events"),1);
    assert(!strcmp(word(check,"kind"),"Forecast")&&!field(check,"pnl"));
    eq(scalar(check,"return_bp"),f->mean_return);
    eq(scalar(field(check,"signal"),"net_bp"),projected);
    json_object_put(view);
    disconnect_feed(&d);
    assert(f->completed==1&&!f->pending.at);

    // The baseline flow, depth, impulse, efficiency and range checks pass
    // here. Additional fees alone can switch off a pending opportunity.
    d=fresh();
    for(int k=0;k<=60;k++) update(&d,T+k*1000,100+side*k*.01,side);
    assert(p->pos.order==side&&r->net>0&&isnan(r->lag));
    eq(r->net,r->gross-r->cost);
    double net=r->net;
    d.cfg.fee_bp+=10;
    evaluate(&d,T+60010);
    eq(r->net,net-20);
    assert(r->net<0&&!p->pos.order&&!strcmp(r->gate,"Move below trading costs"));
    assert(p->s.checks[0].pending.at==T+60010);
    // Incomplete entry depth and lost connections count as missing outcomes.
    p->book.stamp=T+60200;
    p->book.ask[0].units=p->book.bid[0].units=.01;
    evaluate(&d,T+60200);
    assert(p->s.checks[0].missed==1&&p->s.checks[1].missed==1);
    assert(!f->completed&&!p->s.checks[0].completed);
    d=fresh();
    for(int k=0;k<=60;k++) update(&d,T+k*1000,100+side*k*.01,side);
    evaluate(&d,T+60501);
    assert(isnan(r->net)&&!p->pos.order&&!d.fills);
    disconnect_feed(&d);
    assert(f->missed==1&&!f->pending.at);
}

int main(void) {
    liquidity();lead_lag(0,1);lead_lag(1,-1);decisions(1);decisions(-1);
    trend(1);trend(-1);funding();liquidation();market_errors();
    puts("Verified long/short fills, margin, funding rollover, liquidation, stale data, six signals and decision audit");
}
