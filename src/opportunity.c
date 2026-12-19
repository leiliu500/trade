#include "opportunity.h"
#include <math.h>
#include <string.h>
static const OpPoint *point(const Opportunity *o,int i) {
    return &o->points[(o->next-o->count+i+OP_CAP)%OP_CAP];
}
const char *opportunity_name(int kind) {return kind==1?"breakout continuation":kind==2?"pullback recovery":"none";}
void opportunity_reset(Opportunity *o) {
    uint64_t candidates=o->candidates,blocked=o->cost_blocked;int64_t last=o->last_signal;
    memset(o,0,sizeof(*o));o->candidates=candidates;o->cost_blocked=blocked;o->last_signal=last;
}
int opportunity_update(Opportunity *o,int64_t ts,double bid,double ask,double fee_bps,double slip_bps) {
    if(ts<=0||!isfinite(bid)||!isfinite(ask)||bid<=0||ask<bid||!isfinite(fee_bps)||!isfinite(slip_bps)
        ||fee_bps<0||fee_bps>=10000||slip_bps<0||slip_bps>=10000)return 0;
    if(o->last_sample && ts<=o->last_sample)return 0;
    if(o->last_sample && ts-o->last_sample>5000)opportunity_reset(o);
    if(o->last_sample && ts-o->last_sample<1000)return 0;
    double mid=(bid+ask)/2,f=fee_bps/10000,s=slip_bps/10000;
    o->required_move=10000*(ask*(1+s)*(1+f)/(bid*(1-s)*(1-f))-1);
    double high=mid,low=mid,prior_high=0,base5=0,base30=0,path=0,previous=0,sum_sq=0;
    int64_t base5_ts=0,base30_ts=0;
    for(int i=0;i<o->count;i++) {
        const OpPoint *p=point(o,i);
        if(p->ts>=ts-120000){high=fmax(high,p->mid);low=fmin(low,p->mid);}
        if(p->ts>=ts-60000)prior_high=fmax(prior_high,p->mid);
        if(p->ts<=ts-5000){base5=p->mid;base5_ts=p->ts;}
        if(p->ts<=ts-30000){base30=p->mid;base30_ts=p->ts;}
    }
    o->ready=o->count&&point(o,0)->ts<=ts-120000&&base5_ts>=ts-6500&&base30_ts>=ts-31500;
    if(base30) {
        previous=base30;
        for(int i=0;i<o->count;i++) {const OpPoint *p=point(o,i);if(p->ts>base30_ts){double r=10000*log(p->mid/previous);sum_sq+=r*r;path+=fabs(p->mid-previous);previous=p->mid;}}
        double r=10000*log(mid/previous);sum_sq+=r*r;path+=fabs(mid-previous);
    }
    o->momentum_5=base5?10000*(mid/base5-1):0;
    o->momentum_30=base30?10000*(mid/base30-1):0;
    o->efficiency_30=path>0?fmax(-1,fmin(1,(mid-base30)/path)):0;
    o->range_120=10000*(high/low-1);
    o->range_coverage=o->required_move>0?o->range_120/o->required_move:1;
    o->breakout_60=prior_high?10000*(mid/prior_high-1):0;
    o->recovery=high>low?(mid-low)/(high-low):0;
    o->volatility_30=sqrt(sum_sq);
    o->momentum_threshold=fmax(5,2*o->volatility_30);
    o->breakout_threshold=fmax(0.5,fmax(10000*(ask-bid)/mid,0.5*o->volatility_30/sqrt(30)));
    o->recovery_threshold=fmax(2,o->volatility_30*sqrt(5.0/30));
    o->kind=0;
    if(o->ready) {
        if(o->momentum_30>=o->momentum_threshold&&o->efficiency_30>=0.35&&o->breakout_60>=o->breakout_threshold&&o->momentum_5>0)o->kind=1;
        else if(o->range_120>=fmax(10,2*o->volatility_30)&&o->recovery>=0.20&&o->recovery<=0.65&&o->momentum_5>=o->recovery_threshold&&o->momentum_30<=0)o->kind=2;
    }
    o->points[o->next]=(OpPoint){ts,mid};o->next=(o->next+1)%OP_CAP;if(o->count<OP_CAP)o->count++;
    o->last_sample=ts;
    if(o->kind&&(!o->last_signal||ts-o->last_signal>=30000)) {
        o->last_signal=ts;o->candidates++;if(o->range_coverage<1)o->cost_blocked++;
        return o->kind;
    }
    return 0;
}
