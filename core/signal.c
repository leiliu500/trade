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
void reset_signal(Signal *s){
    for(int j=0;j<2;j++){
        Forecast *f=&s->checks[j];
        if(f->pending.at) f->missed++;
        f->pending=(Reading){0};
    }
    *s=(Signal){.observed=s->observed,.positive=s->positive,.mean_net=s->mean_net,
        .setups=s->setups,.checks={s->checks[0],s->checks[1]}};
}
// Compare the projection to a delayed two-leg quote at the same size.
// These checks run independently of wallet, cooldown and entry eligibility.
static void check_forecast(Desk *d,int i,bool candidate){
    Pair *p=&d->pairs[i];
    const Reading *r=&p->s.current;
    for(int j=0;j<2;j++){
        Forecast *f=&p->s.checks[j];
        Reading *start=&f->pending;
        if(!start->at){
            if(candidate&&isfinite(r->net)&&(r->net>0)==j&&
               d->now+d->cfg.latency_ms+35000<p->ref.end){
                *start=*r;
                f->filled=0;
                f->funding=p->ref.hourly_usd;
            }
            continue;
        }
        Time target=f->filled?f->filled+30000:start->at+d->cfg.latency_ms;
        if(d->now>target+2000){
            f->missed++;
            *start=(Reading){0};
            continue;
        }
        if(p->book.stamp<target||d->now-p->book.stamp>500) continue;
        double qty;
        int side=start->side;
        double px=execution(p,f->filled?-side:side,start->size,d->cfg.slip_bp,&qty);
        if(qty<start->size-p->contract.lot*.5){
            f->missed++;
            *start=(Reading){0};
            continue;
        }
        if(!f->filled){
            f->entry=px;
            f->filled=d->now;
            continue;
        }
        double fees=(px+f->entry)*d->cfg.fee_bp/10000;
        double carry=side*f->funding*(d->now-f->filled)/HOUR;
        double net=10000*(side*(px-f->entry)-fees-carry)/f->entry;
        f->completed++;
        f->positive+=net>0;
        f->mean_projection+=(start->net-f->mean_projection)/f->completed;
        f->mean_return+=(net-f->mean_return)/f->completed;
        report(d,i,"Forecast",side>0?"30s long check":"30s short check",0,0,0,net);
        d->events[(d->seq-1)%AUDIT].signal=*start;
        *start=(Reading){0};
    }
}
// Measure one independent delayed minimum-lot observation at a time.
// This diagnostic never touches the paper balance or generates fills.
static void observe(Desk *d,int i,int dir) {
    Pair *p=d->pairs+i;
    Signal *s=&p->s;
    if(!s->probe_side){
        if(!dir||d->now+65000>=p->ref.end) return;
        s->probe_side=dir; s->probe_at=d->now; s->probe_filled=0;
        s->probe=s->current;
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
    d->events[(d->seq-1)%AUDIT].signal=s->probe;
}

void update_signal(Desk *d,int i) {
    Pair *p=&d->pairs[i];
    Signal *s=&p->s;
    Time now=d->now;
    s->direction=s->baseline=0;
    if(!ready(d,i)){
        // A brief funding/mark rollover pauses entries without discarding
        // fifteen minutes of otherwise continuous price history.
        if(s->started&&(!p->book.synced||now-p->book.stamp>MAX_AGE||
           now-s->last_sample>MAX_AGE)) reset_signal(s);
        p->gate=!p->contract.received?"Awaiting specifications":
            !p->contract.enabled||p->ref.suspended?"Contract unavailable":
            !p->book.synced||now-p->book.stamp>MAX_AGE?"Awaiting fresh book":"Awaiting mark and rate";
        return;
    }
    if(s->last_sample&&now-s->last_sample>MAX_AGE) reset_signal(s);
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
    int dir=(buying>0)-(buying<0);
    // Cache only completed seconds. Include the latest mid on every event.
    if(rollover){
        double total=0;
        s->high=s->latest=s->oldest=s->path=0;
        s->low=INFINITY;
        for(int k=1;k<=60;k++){
            Bucket *v=second(s,now-1000*k);
            if(!v->mid) continue;
            s->high=fmax(s->high,v->mid);
            s->low=fmin(s->low,v->mid);
            total+=v->volume;
            if(k<=15){
                if(!s->latest) s->latest=v->mid;
                else s->path+=fabs(s->oldest-v->mid);
                s->oldest=v->mid;
            }
        }
        s->intensity=total/12;
        // Longer features are cached once per second, outside the per-message
        // depth calculations. Incomplete windows remain unavailable.
        for(int h=0;h<2;h++){
            int seconds=h?900:300;
            double last=0;
            s->slow_high[h]=s->slow_path[h]=s->slow_sum[h]=0;
            s->slow_low[h]=INFINITY;
            s->slow_count[h]=0;
            for(int k=1;k<=seconds;k++){
                Bucket *v=second(s,now-1000*k);
                if(!v->mid) continue;
                s->slow_count[h]++;s->slow_sum[h]+=v->mid;
                s->slow_high[h]=fmax(s->slow_high[h],v->mid);
                s->slow_low[h]=fmin(s->slow_low[h],v->mid);
                if(last) s->slow_path[h]+=fabs(last-v->mid);
                last=v->mid;
            }
            s->slow_oldest[h]=last;
        }
    }
    double path=s->path+fabs(mid-s->latest);
    s->range=10000*(fmax(s->high,mid)-fmin(s->low,mid))/mid;
    s->impulse=s->oldest?10000*(mid-s->oldest)/mid:0;
    s->response=s->oldest&&path>0?(mid-s->oldest)/path:0;
    for(int h=0;h<2;h++){
        s->slow_range[h]=s->slow_impulse[h]=s->slow_response[h]=0;
        s->location[h]=s->deviation[h]=s->breakout[h]=0;
        if(s->slow_count[h]!=(h?900:300)) continue;
        double travel=s->slow_path[h]+fabs(mid-s->latest);
        s->slow_range[h]=10000*(fmax(s->slow_high[h],mid)-fmin(s->slow_low[h],mid))/mid;
        s->slow_impulse[h]=10000*(mid-s->slow_oldest[h])/mid;
        s->slow_response[h]=travel>0?(mid-s->slow_oldest[h])/travel:0;
        double width=fmax(p->contract.tick,s->slow_high[h]-s->slow_low[h]);
        s->location[h]=fmax(-1,fmin(1,(2*mid-s->slow_high[h]-s->slow_low[h])/width));
        s->deviation[h]=fmax(-1,fmin(1,(mid-s->slow_sum[h]/s->slow_count[h])/width));
        s->breakout[h]=fmax(-1,fmin(1,(fmax(0,mid-s->slow_high[h])-fmax(0,s->slow_low[h]-mid))/width));
    }
    measure(d,i,mid,volume,buying);
    Reading *r=&s->current;
    if(now-s->started<60000){p->gate=r->gate="Building 60s window";return;}
    const char *wait=NULL;
    if(spread>3) wait="Spread wide";
    else if(now-s->last_trade>1800||volume<2*p->contract.lot) wait="Awaiting trade flow";
    else if(fabs(s->flow)<.50||volume<s->intensity) wait="Mixed trade flow";
    else if(dir*s->depth<.10) wait="Depth disagrees";
    else if(dir*s->response<.45||dir*s->impulse<2) wait="Weak price response";
    observe(d,i,wait?0:dir);
    bool candidate=!wait;
    if(candidate){
        if(!r->size) wait="Insufficient two-sided depth";
        else if(!isfinite(r->net)) wait="Awaiting fresh depth history";
        else if(dir*r->absorption>=.80) wait="Aggressive flow absorbed";
        else if(s->range<s->hurdle*1.25) wait="Range below cost buffer";
        else if(r->net<=0) wait="Move below trading costs";
        else if(s->observed>=12&&s->mean_net<=0) wait="Negative recent outcomes";
        else if(p->ref.end-now<5000) wait="Funding rollover";
    }
    if(!wait) s->direction=s->baseline=dir;
    p->gate=r->gate=wait?wait:dir>0?"Long setup":"Short setup";
    if(s->probe_side&&!s->probe.gate) s->probe.gate=r->gate;
    check_forecast(d,i,candidate);
    if(using_model(p,now)){
        apply_model(d,i);
        wait=p->s.direction?NULL:r->gate;
    }
    // Audit the first rejection and subsequent changes, without logging
    // thousands of repeated decisions on an unchanged book.
    if(candidate&&wait&&!d->halted&&!p->pos.units&&!p->pos.order&&now>=p->pos.cooldown&&
       now-s->last_rejection>=5000&&(s->rejection!=wait||now-s->last_rejection>=60000)){
        report(d,i,"Filtered",wait,0,0,0,0);
        d->events[(d->seq-1)%AUDIT].signal=*r;
        s->last_rejection=now;
        s->rejection=wait;
    }
}
