#include "nova.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define LEN(a) (sizeof(a)/sizeof((a)[0]))

/* Keep the long trend and each contract's premium in separate time series.
   No gap filling, clock advancement by quote bursts or reuse across symbols. */
void n_qqq_observe(NEngine *e,int asset,bool reset) {
  if(asset<4||asset>=N_ASSETS||e->assets[asset].group!=4)return;
  NQQQHistory *h=&e->qqq;
  if(!e->market_open_ms||e->now_ms<e->market_open_ms||e->now_ms>=e->market_close_ms)return;
  if(h->session!=e->market_open_ms) {
    h->session=e->market_open_ms;h->count=0;memset(h->quotes,0,sizeof(h->quotes));
  }
  bool stock=asset==4;
  NPoint *points=stock?h->stock:h->premium[asset-5];
  unsigned size=stock?LEN(h->stock):LEN(h->premium[0]);
  uint64_t *count=stock?&h->count:&h->quotes[asset-5];
  if(reset)*count=0;
  if(*count) {
    uint64_t dt=e->now_ms-points[(*count-1)%size].at;
    if(dt<1000)return;
    if(dt>5000)*count=0;
  }
  points[(*count)++%size]=(NPoint){e->now_ms,e->assets[asset].mid};
}

static double move(double to,double from) { return log(to/from)*10000; }

NQQQPath n_qqq_path(const NEngine *e) {
  const NQQQHistory *h=&e->qqq;
  const NAsset *a=&e->assets[4];
  NQQQPath p={0};
  if(!a->valid||!h->count||h->session!=e->market_open_ms||
     e->now_ms-h->stock[(h->count-1)%LEN(h->stock)].at>2000)return p;
  uint64_t newest=h->stock[(h->count-1)%LEN(h->stock)].at;
  double mid=a->mid,recent_hi=mid,recent_lo=mid,prior_hi=0,prior_lo=INFINITY;
  double m5=0,m10=0,m20=0,m60=0,m180=0;
  for(unsigned k=0;k<h->count&&k<LEN(h->stock);k++) {
    NPoint q=h->stock[(h->count-1-k)%LEN(h->stock)];
    uint64_t age=e->now_ms-q.at;
    if(age<5000){recent_hi=fmax(recent_hi,q.mid);recent_lo=fmin(recent_lo,q.mid);}
    else if(!m60){prior_hi=fmax(prior_hi,q.mid);prior_lo=fmin(prior_lo,q.mid);}
    if(age>=5000&&!m5)m5=q.mid;
    if(age>=10000&&!m10)m10=q.mid;
    if(age>=20000&&!m20)m20=q.mid;
    if(age>=60000&&!m60)m60=q.mid;
    if(newest-q.at>=180000){m180=q.mid;break;}
  }
  if(!m20)return p;
  p.short_ready=true;
  p.noise=fmax(2,e->ext.features[4].noise_bps);
  p.move5=move(mid,m5);p.move20=move(mid,m20);
  p.acceleration=p.move5-move(m5,m10);
  if(m60) {
    p.move60=move(mid,m60);
    p.failed_up=recent_hi>prior_hi&&mid<prior_hi&&move(recent_hi,mid)>=p.noise;
    p.failed_down=recent_lo<prior_lo&&mid>prior_lo&&move(mid,recent_lo)>=p.noise;
  }
  if(m180){p.move180=move(mid,m180);p.ready=true;}
  return p;
}

const char *n_qqq_trend_block(const NEngine *e,int side,NPolicy *policy) {
  NQQQPath p=n_qqq_path(e);
  if(!p.ready)return "QQQ building 180s history";
  double fast=side*p.move5,accel=side*p.acceleration;
  if(side>0?p.failed_up:p.failed_down)return "QQQ failed breakout";
  if(side*p.move20<p.noise||side*p.move60<p.noise||side*p.move180<p.noise)
    return "QQQ conflicting 20/60/180s trends";
  if(side*p.move20>=2*p.noise&&accel<=-p.noise&&fast<p.noise)
    return "QQQ breakout exhausted";
  double previous=fast-accel;
  bool recovery=previous<0;
  /* A one-tick dip followed by a bounce is not a confirmed pullback. */
  if(recovery&&(-previous<p.noise||fast < -previous))return "QQQ waiting for pullback recovery";
  if(fast<.5*p.noise)return "QQQ momentum below noise threshold";
  snprintf(policy->rationale,sizeof(policy->rationale),
    "%s %s | 20/60/180s %+.2f/%+.2f/%+.2f bps | 5s acceleration %+.2f bps",
    side>0?"Call":"Put",recovery?"pullback recovery":"continuation",
    p.move20,p.move60,p.move180,p.acceleration);
  return NULL;
}

double n_option_cost(const NEngine *e,const NAsset *a) {
  return 2*e->cfg.option_fee/(a->mid*100)*10000+2*e->cfg.slippage_bps+
    (a->ask-a->bid)/a->mid*10000;
}

/* Compare costs and movement in the same option's premium bps. */
double n_qqq_range(const NEngine *e,int asset) {
  if(asset<5||asset>=N_ASSETS||e->assets[asset].group!=4)return 0;
  const NQQQHistory *h=&e->qqq;
  const NAsset *a=&e->assets[asset];
  if(!a->valid||e->now_ms-a->recv_ms>5000||h->session!=e->market_open_ms)return 0;
  const NPoint *quotes=h->premium[asset-5];
  uint64_t count=h->quotes[asset-5],span=0;
  if(!count)return 0;
  uint64_t newest=quotes[(count-1)%LEN(h->premium[0])].at;
  double hi=a->mid,lo=hi;
  for(unsigned k=0;k<count&&k<LEN(h->premium[0]);k++) {
    NPoint q=quotes[(count-1-k)%LEN(h->premium[0])];
    if(e->now_ms-q.at>60000)break;
    span=newest-q.at;hi=fmax(hi,q.mid);lo=fmin(lo,q.mid);
  }
  return span>=20000?(hi-lo)/a->mid*10000:0;
}

/* No timeout exit for a merely weak premium. Require the underlying to
   reverse as well. Keep the usual protective exits and delayed fills. */
const char *n_qqq_exit(const NEngine *e,int side,double net) {
  const NTradeMeta *m=&e->ext.trades[4];
  NQQQPath p=n_qqq_path(e);
  if(!p.short_ready)return NULL;
  bool failed=side>0?p.failed_up:p.failed_down;
  double fast=side*p.move5;
  bool reversal=side*p.move20<=-p.noise&&side*p.move60<=-p.noise&&fast<0&&
    (failed||(fast-side*p.acceleration<0&&side*p.move180<0&&p.ready));
  if(e->now_ms-m->opened_ms>=60000&&net<0&&net<=-2*m->cost_bps&&reversal&&
     side*move(e->assets[4].mid,m->entry_underlying)<=-p.noise)
    return failed?"QQQ failed breakout":"QQQ momentum reversal";
  if(net>0&&m->mfe_bps>=1.5*m->cost_bps&&(failed||fast<0)) {
    /* Tighten on fading momentum, allowing room for larger premium swings.
       The existing half-gain retracement remains the outer limit. */
    double range=n_qqq_range(e,e->positions[4].asset);
    double trail=fmax(m->cost_bps,fmin(m->mfe_bps/2,fmax(m->mfe_bps,range)/4));
    if(net<=m->mfe_bps-trail)return "QQQ fading momentum";
  }
  return NULL;
}
