#include "desk.h"
#include <math.h>
#include <stdlib.h>

// Each slot holds the last fresh book received in a 100 ms interval.
// Never substitute a newer sample for an absent historical one.
static const BookSample *past(const BookWindow *w,Time target){
    if(target<=0) return NULL;
    int k=(target/100)%FAST_SLOTS;
    for(int j=0;j<=5;j++){
        const BookSample *v=&w->frames[(k+FAST_SLOTS-j)%FAST_SLOTS];
        if(v->at&&v->at<=target&&target-v->at<=500) return v;
    }
    return NULL;
}
static double clip(double v){
    return fmax(-1,fmin(1,v));
}
static double lost(double before,double now){
    return before>0?fmax(0,1-now/before):0;
}
// Track a discrete depth shock. Repeated trades or timer pulses cannot
// complete a recovery without a new quote. A timeout is a censored sample.
static void refill(Recovery *r,Time now,double previous,double current,bool changed){
    if(r->active&&(now-r->started>=3000||(changed&&current>=r->target))){
        r->elapsed=fmin(3000,now-r->started);
        r->ended=now;
        r->active=false;
    }
    if(!r->active&&changed&&lost(previous,current)>=.35){
        *r=(Recovery){.started=now,.target=.90*previous,.active=true};
    }
}
static double speed(const Recovery *r,Time now,double *ms){
    if(r->active){
        *ms=NAN;
        return -(now-r->started)/3000.;
    }
    if(!r->ended||now-r->ended>=5000){
        *ms=NAN;
        return NAN;
    }
    *ms=r->elapsed;
    return (1-r->elapsed/1500.)*(1-(now-r->ended)/5000.);
}
// Incremental VWAP cost beyond the best price, before slippage and tick
// rounding. Use the same displayed participation cap as simulated fills.
static double walk(const Level *levels,int n,double qty,int side,double mid){
    double total=0,left=qty;
    for(int k=0;k<n&&left>0;k++){
        double q=fmin(left,levels[k].units*.10);
        total+=q*(levels[k].px-levels[0].px);
        left-=q;
    }
    return side*10000*total/(mid*qty);
}
static double available(const Level *levels,int n){
    double qty=0;
    for(int k=0;k<n;k++) qty+=levels[k].units;
    return qty*.10;
}
static double five(const Level *levels,int n){
    double units=0;
    for(int k=0;k<n&&k<5;k++) units+=levels[k].units;
    return units;
}
void measure(Desk *d,int i,double mid,double volume,double signed_volume){
    Pair *p=&d->pairs[i];
    const Depth *b=&p->book;
    Signal *s=&p->s;
    BookWindow *w=&s->window;
    Time now=d->now;
    int side=(signed_volume>0)-(signed_volume<0);
    Reading *r=&s->current;
    *r=(Reading){.at=now,.side=side,.depletion=NAN,.impact=NAN,.absorption=NAN,
        .lag=NAN,.recovery=NAN,.buy_bp=NAN,.sell_bp=NAN,.net=NAN,.gross=NAN};
    double bids=five(b->bid,b->nb),asks=five(b->ask,b->na);
    bool changed=b->updates!=w->updates||b->stamp!=w->stamp;
    if(changed){
        if(w->stamp&&b->stamp-w->stamp>1000) *w=(BookWindow){0};
        w->stamp=b->stamp;
        w->updates=b->updates;
        w->frames[(now/100)%FAST_SLOTS]=(BookSample){now,mid,bids,asks};
    }
    refill(&w->bid,now,w->prev_bids,bids,changed);
    refill(&w->ask,now,w->prev_asks,asks,changed);
    w->prev_bids=bids;
    w->prev_asks=asks;
    double bid_speed=speed(&w->bid,now,&r->bid_ms),ask_speed=speed(&w->ask,now,&r->ask_ms);
    if(isfinite(bid_speed)||isfinite(ask_speed))
        r->recovery=clip((isfinite(bid_speed)?bid_speed:0)-(isfinite(ask_speed)?ask_speed:0));

    const BookSample *one=past(w,now-1000),*five_sec=past(w,now-5000);
    if(one) r->depletion=1000*(lost(one->asks,asks)-lost(one->bids,bids))/(now-one->at);
    double tick_bp=p->contract.tick*10000/mid;
    double spread=10000*(b->ask[0].px-b->bid[0].px)/mid;
    double qty=fmin(available(b->bid,b->nb),available(b->ask,b->na));
    qty=fmin(qty,fmin(d->cfg.max_trade/mid,p->contract.max_units));
    r->size=floor(qty/p->contract.lot+1e-8)*p->contract.lot;
    if(r->size>0){
        r->buy_bp=walk(b->ask,b->na,r->size,1,mid);
        r->sell_bp=walk(b->bid,b->nb,r->size,-1,mid);
        r->impact=r->buy_bp-r->sell_bp;
    }
    s->hurdle=spread+2*(d->cfg.fee_bp+d->cfg.slip_bp+tick_bp)+
        fmax(0,side*p->ref.hourly_rate)*10000*180/3600;
    if(r->size>0) s->hurdle+=r->buy_bp+r->sell_bp;
    r->cost=s->hurdle;
    if(five_sec&&volume>0){
        double move=10000*(mid/five_sec->mid-1);
        double load=fmin(1,volume/fmax(2*p->contract.lot,s->intensity));
        r->absorption=s->flow*load*(1-fmax(0,clip(side*move/fmax(1,2*tick_bp))));
    }

    // Compare a completed peer impulse to this contract's response through
    // now. All peer inputs predate this evaluation by at least one second.
    const Pair *peer=&d->pairs[1-i];
    if(ready(d,1-i)&&now-peer->book.stamp<=500&&now-b->stamp<=500){
        const BookWindow *other=&peer->s.window;
        const BookSample *a=past(other,now-3000),*z=past(other,now-1000),*local=past(w,now-3000);
        if(a&&z&&local&&llabs(a->at-local->at)<=100){
            double lead=10000*(z->mid/a->mid-1);
            double response=10000*(mid/local->mid-1);
            r->lag=fabs(lead)<1?0:copysign(fmax(0,fabs(lead)-copysign(1,lead)*response),lead);
        }
    }

    if(!side||!r->size||now-s->started<60000||now-b->stamp>500||
       !isfinite(r->depletion)||!isfinite(r->absorption)) return;
    // A bounded continuation scenario, not a fitted return forecast. Positive
    // signs favor longs, except absorption, which opposes the taker side.
    double votes=r->depletion+clip(r->impact/tick_bp)-r->absorption+
        (isfinite(r->lag)?clip(r->lag/3):0)+(isfinite(r->recovery)?r->recovery:0);
    double continuation=2*fmax(0,side*s->impulse)*fabs(s->response);
    r->gross=fmin(fmin(45,s->range),continuation*(1+side*.05*votes));
    r->net=r->gross-r->cost;
}
