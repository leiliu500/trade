#include "desk.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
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
    assert(p->decisions.queued==1&&p->decisions.entry_fills==1&&p->decisions.exit_fills==2);
    assert(!p->decisions.cancelled&&!p->decisions.rejected);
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
    assert(p->decisions.queued==1&&p->decisions.cancelled==1&&!p->decisions.entry_fills);
    bool cancellation=false;
    for(uint64_t n=0;n<d.seq;n++) if(!strcmp(d.events[n%AUDIT].kind,"Cancelled")){
        assert(!strcmp(d.events[n%AUDIT].note,"Move below trading costs"));
        cancellation=true;
    }
    assert(cancellation);
    Json *state=summary(&d,0);
    Json *decision=field(json_object_array_get_idx(field(state,"markets"),0),"decision");
    assert(!strcmp(word(decision,"strategy"),"baseline")&&!strcmp(word(decision,"action"),"wait"));
    eq(scalar(decision,"entries_cancelled"),1);
    eq(scalar(decision,"entry_fills"),0);
    json_object_put(state);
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


// Known triangular price paths are for exercising decisions, never for
// estimating the economics of the Kraken strategy.
static Frame history[BATCH_ROWS];
static void horizon_decisions(int hold,int side){
    Desk d=fresh();
    Pair *p=d.pairs;
    int factor=hold==300?9:11;
    p->study=(Study){.approved=true,.tested=T-1,.contract=p->contract,
        .model={.anchor=-1,.hold_s=hold,.stop_scale=1}};
    p->study.model.weight[factor]=40;
    for(int k=0;k<=hold;k++){
        update(&d,T+k*1000,100+side*k*.001,side);
        if(k<hold) assert(!p->pos.order&&!p->pos.units);
    }
    assert(p->s.range<p->s.current.cost&&p->pos.order==side);
    assert(p->s.current.model_id==T-1&&p->s.direction==side);
    update(&d,T+hold*1000+300,100+side*(hold+.3)*.001,side);
    assert(p->pos.units*side>0&&p->pos.hold_s==hold);
    // A short reference rollover must pause entries without losing the window.
    Time started=p->s.started,now=d.now;
    p->ref.end=now;
    evaluate(&d,now+1);
    assert(!ready(&d,0)&&!p->s.direction&&p->s.started==started);
    reference(&d,0,(Reference){now+2,now+HOUR,100+side*hold*.001,0,0,100,false});
    evaluate(&d,now+2);
    assert(p->s.started==started&&p->s.slow_range[hold==900]>p->s.range);
}
static void trailing_features(void){
    for(int k=0;k<=901;k++){
        double mid=100+k*.001;
        history[k]=(Frame){.now=T+k*1000,
            .book={.bid={{mid-.01,1}},.ask={{mid+.01,1}}}};
    }
    restore_trailing_features(history,899);
    assert(history[899].slow_range[0]>0&&!history[899].slow_range[1]);
    restore_trailing_features(history,900);
    eq(history[900].x[9],1);eq(history[900].x[11],1);
    eq(history[900].x[10],1);eq(history[900].x[12],1);
    double previous=history[900].slow_range[1];
    history[901].book.bid[0].px=200; // Future quotes cannot enter trailing features.
    restore_trailing_features(history,900);
    eq(previous,history[900].slow_range[1]);
    for(int k=400;k<=900;k++) history[k].now+=2000; // Missing coverage disqualifies the longer window.
    restore_trailing_features(history,900);
    assert(!history[900].slow_range[1]);
}
static void sample_history(int factor,int bias){
    for(int j=0;j<BATCH_ROWS;j++){
        int k=j%240;
        Time t=T+1000*j+100;
        int sign=k<120?1:-1;
        double mid=100+.03*(k<120?k:240-k);
        Frame *f=&history[j];
        *f=(Frame){.now=t,.end=(t/HOUR+1)*HOUR,.mark=mid,.funding=.001,.rate=.00001,
            .size=9,.cost=16,.range=40,.slow_range={40,40},.eligible=true,
            .book={.nb=1,.na=1,.stamp=t-30,.synced=true,
                    .bid={{mid-.01,1000}},.ask={{mid+.01,1000}}}};
        f->x[factor]=bias*sign;
    }
}
static void learning(void){
    Desk d=fresh();
    Instrument *c=&d.pairs[0].contract;
    Study a,b;
    sample_history(0,1);
    Frame parsed;
    Json *v=frame_json(history);
    assert(parse_frame(v,&parsed));
    eq(parsed.book.bid[0].px,history[0].book.bid[0].px);
    eq(parsed.x[0],1);
    putn(v,"range",-1);
    assert(!parse_frame(v,&parsed));
    json_object_put(v);
    research(history,299,c,d.cfg,&a);
    assert(!a.candidates&&!a.approved);
    research(history,TRAIN_ROWS,c,d.cfg,&a);
    assert(a.candidates==420&&!a.approved&&!a.tested&&a.train.trades>=12);
    assert(a.train.active_blocks==4&&a.horizon_candidates[4]==84);
    Study frozen=a;
    validate_model(history,c,d.cfg,&a);
    assert(a.approved&&a.validated&&a.test[0].trades>=4&&a.test[1].trades>=4);
    assert(a.stress[0].trades>=4&&a.stress[1].trades>=4);
    assert(a.model.weight[0]>0&&a.model.weight[1]==0);
    // Removing quote coverage or raising costs after training must be able
    // to disqualify a previously promising candidate.
    b=frozen;
    history[BATCH_ROWS-1].now+=3*HOUR;
    validate_model(history,c,d.cfg,&b);
    assert(!b.approved&&!b.validated);
    history[BATCH_ROWS-1].now-=3*HOUR;
    Limits expensive=d.cfg;
    expensive.fee_bp=100;
    b=frozen;
    validate_model(history,c,expensive,&b);
    assert(b.validated&&!b.approved&&b.test[0].net<0);
    // Alter only the final block. Neither the fit nor first block may change.
    for(int j=TRAIN_ROWS+TEST_ROWS;j<BATCH_ROWS;j++) history[j].x[0]*=-1;
    research(history,BATCH_ROWS,c,d.cfg,&b);
    assert(b.validated&&!b.approved&&b.test[1].net<0);
    eq(a.test[0].net,b.test[0].net);
    eq(a.train.net,b.train.net);
    assert(a.model.anchor==b.model.anchor&&a.model.hold_s==b.model.hold_s);
    for(int j=0;j<2*FACTORS;j++) eq(a.model.weight[j],b.model.weight[j]);
    // An independent second market can learn a different input and sign.
    sample_history(7,-1);
    research(history,BATCH_ROWS,c,d.cfg,&b);
    assert(b.approved&&b.model.weight[7]<0&&b.model.weight[0]==0);
    d.now=a.tested+100;
    a.updated=b.updated=d.now;
    Study invalid=a;
    invalid.baseline[0].net=a.test[0].net;
    assert(!publish_study(&d,0,&invalid));
    invalid=a;
    invalid.test[1].trades=3;
    assert(!publish_study(&d,0,&invalid));
    invalid=a;
    invalid.stress[1].trades=3;
    assert(!publish_study(&d,0,&invalid));
    invalid=a;
    invalid.train.net=0;
    assert(!publish_study(&d,0,&invalid));
    invalid=a;
    invalid.train.trades=0;
    assert(!publish_study(&d,0,&invalid));
    invalid=a;
    invalid.test[0].active_blocks=3;
    assert(!publish_study(&d,0,&invalid));
    invalid=a;
    invalid.model.hold_s=301;
    assert(!publish_study(&d,0,&invalid));
    invalid=a;
    invalid.contract.bands[0].maintenance+=.01;
    assert(!publish_study(&d,0,&invalid));
    invalid=a;
    invalid.model.weight[2]=NAN;
    assert(!publish_study(&d,0,&invalid));
    d.pairs[0].pos.order=1;
    assert(!publish_study(&d,0,&a));
    d.pairs[0].pos.order=0;
    d.pairs[0].pos.units=1;
    assert(!publish_study(&d,0,&a));
    d.pairs[0].pos.units=0;
    assert(publish_study(&d,0,&a)&&!publish_study(&d,0,&a));
    assert(using_model(&d.pairs[0],d.now)&&!using_model(&d.pairs[1],d.now));
    assert(publish_study(&d,1,&b));
    d.pairs[1].contract.max_units+=1;
    assert(!using_model(&d.pairs[1],d.now));
    d.pairs[1].contract.max_units-=1;
    assert(!using_model(&d.pairs[0],a.tested+3*HOUR));
    // Exercise hot-loop inference and stop sizing on a fresh live-style book.
    Time base=d.now+1000;
    for(int i=0;i<NPAIR;i++) d.pairs[i].contract.received=base;
    int warm=a.model.hold_s>=300?a.model.hold_s:60;
    for(int j=0;j<=warm;j++) update(&d,base+1000*j,100+j*.01,1);
    Pair *p=&d.pairs[0];
    assert(p->pos.order==1&&p->s.current.model_id==a.tested);
    update(&d,base+warm*1000+300,100+warm*.01+.01,1);
    assert(p->pos.units>0&&p->pos.hold_s==a.model.hold_s&&p->pos.stop_bp<=24);
    assert(p->pos.target_bp<=45&&p->pos.model_id==a.tested);
    double initial_stop=p->pos.stop_bp;
    update(&d,base+warm*1000+1000,100+warm*.01+.02,1);
    eq(initial_stop,p->pos.stop_bp);
    Study failed={.updated=d.now,.tested=d.now-1,.through=d.now-1,.reason="Failed unseen comparison"};
    assert(!publish_study(&d,0,&failed));
    assert(publish_study(&d,1,&failed));
    assert(using_model(p,d.now)&&!using_model(p+1,d.now));
    // No evidence, no promotion. Invalid order also fails closed.
    for(int k=0;k<BATCH_ROWS;k++) history[k].eligible=false;
    research(history,BATCH_ROWS,c,d.cfg,&a);
    assert(!a.approved&&!a.candidates&&!a.validated);
    history[2].now=history[1].now;
    research(history,BATCH_ROWS,c,d.cfg,&a);
    assert(!a.approved&&!a.tested);
}

static void coordinators(void){
    bool a[CANDIDATES],b[CANDIDATES];
    Json *memory=json_tokener_parse("[{\"candidate_id\":9,\"training\":{\"net_usd\":2}}]");
    deterministic_plan(T,0,memory,a);deterministic_plan(T,0,memory,b);
    assert(!memcmp(a,b,sizeof a)&&a[8]&&a[9]&&a[10]);
    for(int f=0;f<3;f++)for(int h=0;h<2;h++){
        int covered=0;for(int k=0;k<6;k++)covered+=a[LEGACY_CANDIDATES+f*12+h*6+k];
        assert(covered>=3);
    }
    int count=0;for(int k=0;k<CANDIDATES;k++)count+=a[k];assert(count==SEARCH_BUDGET);
    deterministic_plan(T,1,memory,b);assert(memcmp(a,b,sizeof a));json_object_put(memory);
    memset(a,0,sizeof a);count=0;
    Json *ids=json_tokener_parse("[0,1,419]");assert(extend_plan(ids,a,&count)&&count==3);
    assert(!extend_plan(ids,a,&count)&&count==3);json_object_put(ids);
    memcpy(b,a,sizeof a);
    ids=json_tokener_parse("[3,456]");assert(!extend_plan(ids,a,&count));json_object_put(ids);
    assert(!memcmp(a,b,sizeof a)&&count==3);
    ids=json_tokener_parse("[3,4.5]");assert(!extend_plan(ids,a,&count));json_object_put(ids);
    ids=json_tokener_parse("[3,2147483648]");assert(!extend_plan(ids,a,&count));json_object_put(ids);
    assert(!extend_plan(NULL,a,&count));
    memset(a,0,sizeof a);for(int k=0;k<48;k++)a[k]=true;count=48;
    ids=json_tokener_parse("[49]");assert(!extend_plan(ids,a,&count)&&count==48);json_object_put(ids);

    Desk source=fresh(),first=fresh(),second=fresh();
    sample_history(0,1);
    memory=json_object_new_array();deterministic_plan(T,0,memory,a);json_object_put(memory);
    Study winner;research_selected(history,BATCH_ROWS,&source.pairs[0].contract,source.cfg,a,&winner);
    assert(winner.search.requested==48&&winner.candidates>0&&winner.approved);
    Time base=winner.tested+1000;source.now=first.now=second.now=base;winner.updated=base;
    for(int i=0;i<NPAIR;i++)source.pairs[i].contract.received=base;
    first.pairs[0].contract=source.pairs[0].contract;
    assert(publish_study(&first,0,&winner));
    int warm=winner.model.hold_s>=300?winner.model.hold_s:60;
    for(int k=0;k<=warm;k++){
        update(&source,base+1000*k,100+k*.01,1);
        benchmark_step(&first,&source,true);benchmark_step(&second,&source,true);
    }
    assert(first.pairs[0].pos.order==1&&!second.pairs[0].pos.order&&!second.fills);
    uint64_t cancelled=first.pairs[0].decisions.cancelled;
    benchmark_step(&first,&source,false);
    assert(!first.pairs[0].pos.order&&first.pairs[0].decisions.cancelled==cancelled+1);
    assert(first.pairs[0].decisions.cancel_causes[OC_DISABLED]==1);
    assert(first.pairs[0].opportunities.blocked[OP_DISABLED]>0);
    assert(second.pairs[0].opportunities.blocked[OP_NO_MODEL]>0);
    for(int k=1;k<=6;k++){
        update(&source,source.now+1000,100+warm*.01+k*.01,1);
        benchmark_step(&first,&source,false);
    }
    benchmark_step(&first,&source,true);assert(first.pairs[0].pos.order==1);
    update(&source,source.now+300,100+warm*.01+.07,1);
    benchmark_step(&first,&source,true);
    assert(first.pairs[0].pos.units>0&&first.fills==1);
    double wallet=first.wallet;benchmark_step(&first,&source,false);
    eq(first.wallet,wallet);assert(first.pairs[0].pos.units>0);
    update(&source,source.now+1000,102+warm*.01,1);
    benchmark_step(&first,&source,false);assert(first.pairs[0].pos.reduce);
    update(&source,source.now+300,102+warm*.01,1);
    benchmark_step(&first,&source,false);
    assert(!first.pairs[0].pos.units&&first.pairs[0].pos.roundtrips==1);
    eq(second.wallet,second.cfg.deposit);assert(!second.fills);
}

static void reconcile_funnel(const Funnel *f){
    uint64_t total=f->entry_ready;
    for(int k=0;k<OP_COUNT;k++)total+=f->blocked[k];
    assert(total==f->evaluated);
    assert(f->evaluated>=f->usable&&f->usable>=f->above_cost&&f->above_cost>=f->signals);
    assert(f->signals>=f->entry_ready);
}
static void opportunity_diagnostics(void){
    Desk d=fresh();Study a,b;
    ResearchAudit *audit=calloc(1,sizeof *audit);assert(audit);
    bool selected[CANDIDATES]={0};selected[0]=selected[336]=true;
    sample_history(0,1);
    research_selected(history,900,&d.pairs[0].contract,d.cfg,selected,&a);
    research_diagnosed(history,900,&d.pairs[0].contract,d.cfg,selected,&b,audit);
    assert(!memcmp(&a.model,&b.model,sizeof a.model)&&a.candidate_id==b.candidate_id);
    eq(a.train.net,b.train.net);assert(a.train.trades==b.train.trades);
    assert(audit->count==2&&audit->items[0].evaluated&&!audit->items[1].evaluated);
    assert(b.search.requested==2&&b.search.evaluated==1&&b.search.insufficient_labels==1);
    assert(b.search.funnel.signals>0&&b.search.execution.entry_fills>0&&b.search.completed>0);
    reconcile_funnel(&b.search.funnel);
    assert(b.search.execution.entry_fills==audit->items[0].score.execution.entry_fills);
    Json *rows=research_audit_json(audit);
    assert(!strcmp(word(json_object_array_get_idx(rows,1),"status"),"insufficient_labels"));
    json_object_put(rows);
    selected[336]=false;
    for(int k=0;k<900;k++)history[k].range=1;
    research_diagnosed(history,900,&d.pairs[0].contract,d.cfg,selected,&b,audit);
    assert(b.search.funnel.blocked[OP_RANGE]==900&&!b.search.execution.queued);
    reconcile_funnel(&b.search.funnel);
    sample_history(0,1);
    for(int k=0;k<900;k++)memset(history[k].x,0,sizeof history[k].x);
    research_diagnosed(history,900,&d.pairs[0].contract,d.cfg,selected,&b,audit);
    assert(b.search.funnel.blocked[OP_PREDICTION]==900&&!b.search.funnel.above_cost);
    sample_history(0,1);
    for(int k=0;k<900;k++)history[k].size=0;
    research_diagnosed(history,900,&d.pairs[0].contract,d.cfg,selected,&b,audit);
    assert(b.search.funnel.blocked[OP_FLOW]==900&&!b.search.funnel.usable);
    sample_history(0,1);
    for(int k=5;k<900;k++){history[k].now+=3000;history[k].book.stamp+=3000;}
    research_diagnosed(history,900,&d.pairs[0].contract,d.cfg,selected,&b,audit);
    assert(b.search.invalid==1&&audit->items[0].score.invalid_reason==REPLAY_GAP);
    assert(b.search.funnel.evaluated==5);reconcile_funnel(&b.search.funnel);
    // Missing labels are not zero-return simulations and never count as valid.
    for(int k=0;k<900;k++)history[k].eligible=false;
    research_diagnosed(history,900,&d.pairs[0].contract,d.cfg,selected,&b,audit);
    assert(b.search.insufficient_labels==1&&!b.search.evaluated&&!b.search.funnel.evaluated);
    free(audit);
}

// Manual execution is isolated from strategy signals, but shares fills and risk.
static void manual_market(Desk *source,Time now,double price){
    source->now=now;
    for(int i=0;i<NPAIR;i++){
        Pair *p=source->pairs+i;
        p->book.bid[0]=(Level){price-.01,100};
        p->book.ask[0]=(Level){price+.01,100};p->book.stamp=now;
        reference(source,i,(Reference){now,(now/HOUR+1)*HOUR,price,0,0,100,false});
        p->s.direction=-1;p->s.current.gross=-100;p->s.current.net=-120;
    }
}
static void manual_accounts(void){
    for(int i=0;i<NPAIR;i++)for(int side=-1;side<=1;side+=2){
        Desk source=fresh(),d=fresh();d.discretionary=true;
        manual_market(&source,T,100);manual_step(&d,&source);
        assert(!d.fills&&!d.pairs[i].pos.order);
        ManualQuote quote;assert(manual_quote(&d,i,side,25,&quote));
        assert(quote.roundtrip_usd>0&&quote.entry_fee>0);
        assert(!manual_quote(&d,i,side,NAN,&quote));
        assert(!manual_quote(&d,i,side,d.cfg.max_trade+1,&quote));
        assert(manual_order(&source,i,MANUAL_BUY,25,"manual-test-entry"));
        assert(!manual_order(&d,i,side>0?MANUAL_BUY:MANUAL_SELL,25,"manual-test-entry"));
        assert(manual_order(&d,i,MANUAL_BUY,25,"manual-duplicate"));
        // Idle time alone cannot fill against an old book.
        source.now=T+200;manual_step(&d,&source);assert(!d.fills);
        manual_market(&source,T+300,100);manual_step(&d,&source);
        Position *x=&d.pairs[i].pos;
        assert(d.fills==1&&x->units*side>0&&fabs(x->units)*x->basis<=25);
        assert(!strcmp(d.events[(d.seq-1)%AUDIT].request_id,"manual-test-entry"));
        eq(d.wallet,d.cfg.deposit-x->paid);assert(!source.fills);eq(source.wallet,source.cfg.deposit);
        assert(!manual_order(&d,i,MANUAL_CLOSE,0,"manual-test-close"));
        assert(manual_order(&d,i,MANUAL_CANCEL,0,"manual-test-cancel"));
        // A limited book produces a partial reduction, followed by completion.
        manual_market(&source,T+600,100);
        source.pairs[i].book.bid[0].units=source.pairs[i].book.ask[0].units=.1;
        manual_step(&d,&source);assert(d.fills==2&&x->units&&x->order&&!x->roundtrips);
        manual_market(&source,T+900,100);manual_step(&d,&source);
        assert(d.fills==3&&!x->units&&!x->order&&x->roundtrips==1);
        assert(!strcmp(d.events[(d.seq-1)%AUDIT].request_id,"manual-test-close"));
        eq(d.wallet-d.cfg.deposit,x->net);assert(x->net<0&&x->paid>0);
        // Cooldown and halt continue to apply to discretionary entries.
        assert(manual_order(&d,i,MANUAL_BUY,25,"manual-test-again"));
        manual_market(&source,T+50000,100);manual_step(&d,&source);
        assert(!manual_order(&d,i,MANUAL_BUY,25,"manual-test-cancel-entry"));
        assert(!manual_order(&d,i,MANUAL_CANCEL,0,"manual-test-cancel"));
        manual_market(&source,T+50300,100);manual_step(&d,&source);assert(d.fills==3&&!x->order);
        d.halted=true;assert(manual_order(&d,i,MANUAL_BUY,25,"manual-test-halt"));
    }
    Desk source=fresh(),d=fresh();d.discretionary=true;
    manual_market(&source,T,100);manual_step(&d,&source);
    d.pairs[0].book.stamp=T-5000;assert(manual_order(&d,0,MANUAL_BUY,25,"manual-test-stale"));
    manual_step(&d,&source);d.pairs[0].book.ask[0].px=101;
    assert(manual_order(&d,0,MANUAL_BUY,25,"manual-test-spread"));
    manual_step(&d,&source);d.wallet=d.balance=0;
    assert(manual_order(&d,0,MANUAL_BUY,25,"manual-test-margin"));
    d.wallet=d.cfg.deposit;manual_step(&d,&source);
    assert(!manual_order(&d,0,MANUAL_BUY,25,"manual-test-stop"));
    manual_market(&source,T+300,100);manual_step(&d,&source);assert(d.fills==1);
    manual_market(&source,T+600,99);manual_step(&d,&source);
    assert(d.pairs[0].pos.reduce&&!strcmp(d.pairs[0].pos.reason,"Stop"));
    manual_market(&source,T+900,99);manual_step(&d,&source);assert(d.fills==2&&!d.pairs[0].pos.units);
}

static void strategy_families(void){
    Desk causal=fresh();
    for(int k=0;k<=300;k++)update(&causal,T+1000*k,100+.001*k,1);
    Signal *price=&causal.pairs[0].s;
    eq(price->location[0],1);eq(price->deviation[0],.1505/.299);eq(price->breakout[0],.001/.299);
    double boundary=price->slow_high[0],sum=price->slow_sum[0];
    update(&causal,T+300100,110,1);
    eq(price->slow_high[0],boundary);eq(price->slow_sum[0],sum);
    assert(!price->slow_count[1]||!price->slow_range[1]);

    // Both directions in every family can autonomously fill even when the
    // legacy continuation forecast is unavailable; cost and setup gates apply.
    for(int family=1;family<FAMILIES;family++)for(int side=-1;side<=1;side+=2){
        Desk source=fresh(),account=fresh();
        manual_market(&source,T+900000,100);
        Signal *signal=&source.pairs[0].s;
        signal->started=T;signal->last_trade=0;signal->flow=signal->depth=0;
        signal->range=40;signal->slow_range[0]=signal->slow_range[1]=40;
        signal->slow_impulse[0]=signal->slow_impulse[1]=(family==3?-side:side)*30;
        signal->slow_response[0]=signal->slow_response[1]=(family==3?-side:side)*.8;
        signal->impulse=side*10;signal->response=side*.5;
        signal->location[0]=side;signal->deviation[0]=-side*.5;signal->breakout[0]=side*.1;
        signal->current=(Reading){.at=source.now,.size=5,.cost=14,.net=NAN,.gross=NAN};
        Frame f,parsed;assert(capture_frame(&source,0,&f)&&!f.eligible&&f.market_eligible);
        Json *raw=frame_json(&f);assert(parse_frame(raw,&parsed));eq(parsed.deviation[0],f.deviation[0]);
        json_object_object_del(raw,"location_5m");assert(!parse_frame(raw,&parsed));json_object_put(raw);
        Pair *p=account.pairs;
        p->study=(Study){.approved=true,.tested=source.now-1,.contract=source.pairs[0].contract,
            .model={.family=family,.anchor=-1,.hold_s=300,.stop_scale=1}};
        p->study.model.weight[family==1?2:family==2?4:5]=100;
        benchmark_step(&account,&source,true);assert(p->pos.order==side&&!account.fills);
        manual_market(&source,source.now+300,100);signal->current.at=source.now;
        benchmark_step(&account,&source,true);assert(account.fills==1&&p->pos.units*side>0);
        // Fresh account, same model: raising costs must still suppress entry.
        Desk costly=fresh();costly.pairs[0].study=p->study;signal->current.cost=200;
        benchmark_step(&costly,&source,true);assert(!costly.fills&&!costly.pairs[0].pos.order);
        signal->current.cost=14;
        // An above-cost forecast without the family setup cannot enter.
        if(family==1)signal->slow_response[0]=0;
        if(family==2)signal->breakout[0]=0;
        if(family==3)signal->impulse=-side*10;
        Desk absent=fresh();absent.pairs[0].study=p->study;
        benchmark_step(&absent,&source,true);
        assert(!absent.pairs[0].pos.order&&absent.pairs[0].s.current.blocker==OP_SETUP);
    }
    // New catalog entries are distinct, fit on quote-ready frames, and never
    // obtain promotion from a training-only evaluation.
    sample_history(0,1);
    for(int k=0;k<BATCH_ROWS;k++){
        Frame *f=&history[k];int phase=k%1200;double sign=phase<600?1:-1;
        double mid=100+.01*(phase<600?phase:1200-phase);
        f->mark=mid;f->book.bid[0].px=mid-.01;f->book.ask[0].px=mid+.01;
        f->eligible=false;f->market_eligible=true;f->x[0]=sign;
        f->x[9]=f->x[11]=sign*.75;f->x[10]=f->x[12]=sign*.8;
        f->x[2]=sign*.25;
        for(int h=0;h<2;h++){f->location[h]=sign;f->breakout[h]=sign*.1;f->deviation[h]=-sign*.5;}
    }
    bool selected[CANDIDATES]={0};for(int k=LEGACY_CANDIDATES;k<CANDIDATES;k++)selected[k]=true;
    ResearchAudit *audit=calloc(1,sizeof *audit);assert(audit);Study study;Desk d=fresh();
    research_diagnosed(history,TRAIN_ROWS,&d.pairs[0].contract,d.cfg,selected,&study,audit);
    assert(study.candidates==36&&audit->count==36&&!study.approved&&!study.tested);
    for(int f=1;f<FAMILIES;f++)assert(study.family_search[f].requested==12&&study.family_search[f].evaluated==12);
    Json *rows=research_audit_json(audit);
    for(size_t k=0;k<json_object_array_length(rows);k++)assert(strcmp(word(json_object_array_get_idx(rows,k),"family"),"microstructure"));
    json_object_put(rows);free(audit);
    // Every new family must pass the same chronological promotion mechanism
    // on synthetic predictable data, and fail when unseen direction reverses.
    for(int family=1;family<FAMILIES;family++){
        memset(selected,0,sizeof selected);selected[LEGACY_CANDIDATES+(family-1)*12]=true;
        research_selected(history,BATCH_ROWS,&d.pairs[0].contract,d.cfg,selected,&study);
        assert(study.model.family==family&&study.approved&&study.validated);
        Desk promoted=fresh();promoted.now=study.tested+100;study.updated=promoted.now;
        Study bad=study;bad.model.family=FAMILIES;assert(!publish_study(&promoted,0,&bad));
        assert(publish_study(&promoted,0,&study)&&using_model(promoted.pairs,promoted.now));
        Study frozen=study;frozen.tested=0;frozen.approved=frozen.validated=false;
        for(int k=TRAIN_ROWS+TEST_ROWS;k<BATCH_ROWS;k++){
            for(int j=0;j<FACTORS;j++)history[k].x[j]*=-1;
            for(int h=0;h<2;h++){history[k].location[h]*=-1;history[k].breakout[h]*=-1;history[k].deviation[h]*=-1;}
        }
        validate_model(history,&d.pairs[0].contract,d.cfg,&frozen);assert(!frozen.approved);
        for(int k=TRAIN_ROWS+TEST_ROWS;k<BATCH_ROWS;k++){
            for(int j=0;j<FACTORS;j++)history[k].x[j]*=-1;
            for(int h=0;h<2;h++){history[k].location[h]*=-1;history[k].breakout[h]*=-1;history[k].deviation[h]*=-1;}
        }
    }
}

static void activity_and_reviews(void){
    Desk d=fresh();Study original;bool selected[CANDIDATES]={0};selected[0]=true;
    sample_history(0,1);research_selected(history,BATCH_ROWS,&d.pairs[0].contract,d.cfg,selected,&original);
    assert(original.approved);original.updated=original.tested+100;
    const int holds[]={30,90,180,300,900},trains[]={12,12,12,8,4},tests[]={4,4,4,3,2},quarters[]={4,4,4,2,2};
    for(int k=0;k<5;k++){
        ActivityPolicy p=activity_policy(holds[k]);
        assert(p.training_trades==trains[k]&&p.test_trades==tests[k]&&p.quarters==quarters[k]);
        Study s=original;s.model.hold_s=holds[k];
        s.train.trades=trains[k];s.train.wins=trains[k];s.train.active_blocks=quarters[k];
        assert(training_qualified(&s,&d.cfg));
        s.train.trades--;assert(!training_qualified(&s,&d.cfg));s.train.trades++;
        s.train.active_blocks--;assert(!training_qualified(&s,&d.cfg));s.train.active_blocks++;
        s.train.net=0;assert(!training_qualified(&s,&d.cfg));s.train.net=original.train.net;
        s.labels=299;assert(!training_qualified(&s,&d.cfg));s.labels=original.labels;
        for(int j=0;j<2;j++){
            s.test[j].trades=s.stress[j].trades=tests[k];
            s.test[j].active_blocks=s.stress[j].active_blocks=quarters[k];
        }
        d=fresh();d.now=s.tested+100;
        assert(publish_study(&d,0,&s));
        Study bad=s;bad.updated++;bad.stress[1].trades--;
        assert(!publish_study(&d,0,&bad));bad=s;bad.updated++;bad.test[0].active_blocks--;
        assert(!publish_study(&d,0,&bad));bad=s;bad.updated++;bad.test[1].net=0;
        assert(!publish_study(&d,0,&bad));bad=s;bad.updated++;bad.stress[0].drawdown=d.cfg.halt_pct*.5;
        assert(!publish_study(&d,0,&bad));
        Json *doc=study_json(&s);
        assert(json_object_get_int(field(doc,"minimum_training_trades"))==trains[k]);json_object_put(doc);
    }
    Json *doc=study_json(&original);Study restored;
    assert(parse_study(doc,&original.contract,&restored));
    assert(restored.tested==original.tested&&restored.approved&&restored.validated);
    assert(!memcmp(&original.model,&restored.model,sizeof original.model));
    eq(restored.test[1].net,original.test[1].net);
    puti(doc,"qualification_version",1);assert(!parse_study(doc,&original.contract,&restored));
    puti(doc,"qualification_version",QUALIFICATION_VERSION);
    json_object_object_del(doc,"coefficients");assert(!parse_study(doc,&original.contract,&restored));json_object_put(doc);
    Study reviewed=original;
    assert(!renew_model(history,TEST_ROWS,d.cfg,&reviewed)); // Never reuse the initial tests.
    for(int k=0;k<TEST_ROWS;k++){
        Frame *f=history+k;f->now=original.tested+1000*(k+1);f->book.stamp=f->now-30;
        f->end=(f->now/HOUR+1)*HOUR;
    }
    assert(!renew_model(history,TEST_ROWS-1,d.cfg,&reviewed));
    assert(renew_model(history,TEST_ROWS,d.cfg,&reviewed)&&reviewed.approved&&reviewed.renewals==1);
    assert(reviewed.origin_tested==original.tested&&reviewed.test_first[1]>original.tested);
    assert(!memcmp(&reviewed.model,&original.model,sizeof original.model));
    d=fresh();d.now=original.tested+100;assert(publish_study(&d,0,&original));
    d.now=reviewed.tested+100;reviewed.updated=d.now;
    d.pairs[0].pos.units=1; // Same frozen model can be reviewed during a position.
    assert(publish_study(&d,0,&reviewed));
    assert(using_model(d.pairs,original.tested+MODEL_TTL));
    assert(!using_model(d.pairs,reviewed.tested+MODEL_TTL));
    doc=study_json(&reviewed);assert(parse_study(doc,&reviewed.contract,&restored));json_object_put(doc);
    assert(restored.renewals==1&&restored.test_first[0]==original.test_first[1]);
    Study failed=original;Limits expensive=d.cfg;expensive.fee_bp=100;
    assert(renew_model(history,TEST_ROWS,expensive,&failed)&&!failed.approved);
    for(int k=0;k<TEST_ROWS;k++){
        history[k].now+=TEST_ROWS*1000LL;history[k].book.stamp=history[k].now-30;
        history[k].end=(history[k].now/HOUR+1)*HOUR;history[k].eligible=false;
    }
    assert(renew_model(history,TEST_ROWS,d.cfg,&reviewed)&&!reviewed.approved&&reviewed.test[1].trades==0);
    reviewed.updated=d.now=reviewed.tested+100;
    assert(publish_study(&d,0,&reviewed)&&!using_model(d.pairs,d.now));
    assert(d.pairs[0].pos.units==1); // Revocation does not liquidate or rewrite exits.
    doc=study_json(&reviewed);assert(parse_study(doc,&reviewed.contract,&restored)&&!restored.approved);json_object_put(doc);
    assert(!renew_model(history,TEST_ROWS,d.cfg,&reviewed)); // Failed evidence cannot self-renew.
}

int main(void) {
    activity_and_reviews();
    strategy_families();
    manual_accounts();
    opportunity_diagnostics();
    coordinators();
    trailing_features();horizon_decisions(300,1);horizon_decisions(900,-1);
    learning();
    liquidity();lead_lag(0,1);lead_lag(1,-1);decisions(1);decisions(-1);
    trend(1);trend(-1);funding();liquidation();market_errors();
    puts("Verified long/short fills, margin, funding rollover, liquidation, stale data, signals, independent fits, unseen validation and promotion");
    return 0;
}
