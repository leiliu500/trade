#include "desk.h"
#include <math.h>

static Bucket *second(Signal *s,Time t) {
    Time key=t/1000;
    Bucket *b=&s->samples[(key%WINDOW+WINDOW)%WINDOW];
    if(b->at!=key) *b=(Bucket){.at=key};
    return b;
}
void flow_tick(Pair *p,Time t,double signed_units) {
    Bucket *b=second(&p->s,t);
    b->aggressive+=signed_units;
    b->volume+=fabs(signed_units);
    p->s.last_trade=t;
}
static void clear_window(Signal *s){
    *s=(Signal){.observed=s->observed,.positive=s->positive,.mean_net=s->mean_net,.setups=s->setups};
}
// Measure one independent delayed minimum-lot observation at a time.
// This diagnostic never touches the paper balance or generates fills.
static void observe(Desk *d,int i,int dir) {
    Pair *p=d->pairs+i;
    Signal *s=&p->s;
    if(!s->probe_side){
        if(!dir||d->now+65000>=p->ref.end) return;
        s->probe_side=dir; s->probe_at=d->now; s->probe_filled=0;
        s->probe_funding=p->ref.hourly_usd; s->setups++;
        return;
    }
    Time target=s->probe_filled?s->probe_filled+60000:s->probe_at+d->cfg.latency_ms;
    if(d->now>target+2000){s->probe_side=0;return;}
    if(p->book.stamp<target) return;
    int side=s->probe_side;
    double lot=p->contract.lot,filled;
    double px=execution(p,s->probe_filled?-side:side,lot,d->cfg.slip_bp,&filled);
    if(!filled) return;
    if(!s->probe_filled){
        s->probe_filled=d->now;
        s->probe_entry=px;
        return;
    }
    double paid=(px+s->probe_entry)*d->cfg.fee_bp/10000;
    double carry=side*s->probe_funding*(d->now-s->probe_filled)/HOUR;
    double net=(side*(px-s->probe_entry)-paid-carry)*10000/s->probe_entry;
    s->positive+=net>0;
    s->observed++;
    s->mean_net+=(net-s->mean_net)/fmin(12,s->observed);
    s->probe_side=0;
    report(d,i,"Observation",side>0?"60s long return (bps)":"60s short return (bps)",0,0,0,net);
}

void update_signal(Desk *d,int i) {
    Pair *p=&d->pairs[i];
    Signal *s=&p->s;
    Time now=d->now;
    s->direction=0;
    if(!ready(d,i)){
        if(s->started) clear_window(s);
        p->gate=!p->contract.received?"Awaiting specifications":
            !p->contract.enabled||p->ref.suspended?"Contract unavailable":
            !p->book.synced||now-p->book.stamp>MAX_AGE?"Awaiting fresh book":"Awaiting mark and rate";
        return;
    }
    if(s->last_sample&&now-s->last_sample>MAX_AGE) clear_window(s);
    if(!s->started) s->started=now;
    Depth *b=&p->book;
    double mid=(b->ask[0].px+b->bid[0].px)*.5;
    double spread=10000*(b->ask[0].px-b->bid[0].px)/mid;
    double bids=0,asks=0;
    for(int j=0;j<5;j++){
        if(j<b->nb) bids+=b->bid[j].units/(1+j);
        if(j<b->na) asks+=b->ask[j].units/(1+j);
    }
    s->depth=(bids-asks)/(bids+asks);
    Bucket *cur=second(s,now);
    bool rollover=now/1000!=s->last_sample/1000;
    cur->mid=mid;
    s->last_sample=now;
    double buying=0,volume=0;
    for(int k=0;k<5;k++){
        Bucket *v=second(s,now-1000*k);
        buying+=v->aggressive; volume+=v->volume;
    }
    s->flow=volume>0?buying/volume:0;
    int dir=s->flow>0?1:-1;
    double tick_allowance=2*p->contract.tick*10000/mid;
    s->hurdle=spread+2*(d->cfg.fee_bp+d->cfg.slip_bp)+tick_allowance+
        fmax(0,dir*p->ref.hourly_rate)*10000*180/3600;
    if(now-s->started<60000){p->gate="Building 60s window";return;}
    // Compare the signed price response with all intervening changes.
    // Strong aggressive flow with little displacement suggests absorption.
    if(rollover||!s->range){
        double hi=mid,lo=mid,prior=mid,path=0,old=0,total=0;
        for(int k=1;k<=60;k++){
            Bucket *v=second(s,now-1000*k);
            if(!v->mid) continue;
            hi=fmax(hi,v->mid); lo=fmin(lo,v->mid); total+=v->volume;
            if(k<=15){path+=fabs(prior-v->mid);old=prior=v->mid;}
        }
        s->range=10000*(hi-lo)/mid;
        s->impulse=old?10000*(mid-old)/mid:0;
        s->response=path>0?(mid-old)/path:0;
        s->intensity=total/12;
    }
    const char *wait=NULL;
    if(spread>3) wait="Spread wide";
    else if(now-s->last_trade>1800||volume<2*p->contract.lot) wait="Awaiting trade flow";
    else if(fabs(s->flow)<.50||volume<s->intensity) wait="Mixed trade flow";
    else if(dir*s->depth<.10) wait="Depth disagrees";
    else if(dir*s->response<.45||dir*s->impulse<2) wait="Weak price response";
    observe(d,i,wait?0:dir);
    if(!wait&&s->range<s->hurdle*1.25) wait="Range below cost buffer";
    if(!wait&&s->observed>=12&&s->mean_net<=0) wait="Negative recent outcomes";
    if(!wait&&p->ref.end-now<5000) wait="Funding rollover";
    if(!wait) s->direction=dir;
    p->gate=wait?wait:dir>0?"Long setup":"Short setup";
}
