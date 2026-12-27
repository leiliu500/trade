#include "nova.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

const char *n_crypto_rule(const NEngine *e) {
#ifdef NOVA_CRYPTO_AUDIT
  if(e->legacy_crypto)return N_EARLIER_ENTRY_RULE;
  if(e->trend_only)return N_CRYPTO_TREND_RULE;
  if(e->resume_only)return N_CRYPTO_RESUME_RULE;
#else
  (void)e;
#endif
  return N_CRYPTO_ENTRY_RULE;
}

static double bps(double to,double from) { return log(to/from)*10000; }

/* Split the 15-minute trend before the signal minute. Use recorded
   observations at or before each cutoff, with the current book as endpoint. */
NCryptoPath n_crypto_path(const NEngine *e,int g) {
  NCryptoPath p={0};
  if(g<0||g>=3||!e->assets[g].valid)return p;
  const NCryptoTrend *t=&e->trend[g];
  if(!t->count)return p;
  uint64_t last=t->at[(t->first+t->count-1)%N_TREND_POINTS];
  if(e->now_ms-last>5000||last-t->at[t->first]<N_CRYPTO_TREND_MS)return p;
  double mid=e->assets[g].mid,hi=mid,lo=mid,m60=0;
  for(unsigned k=t->count;k>0;k--) {
    unsigned i=(t->first+k-1)%N_TREND_POINTS;
    uint64_t age=e->now_ms-t->at[i];
    double px=t->mid[i];
    if(!m60){hi=fmax(hi,px);lo=fmin(lo,px);}
    if(age>=15000&&!p.mid15)p.mid15=px;
    if(age>=60000) {
      if(!m60) {
        m60=px;
        p.prior_low=p.prior_high=p.range_start=px;
      }
      p.prior_low=fmin(p.prior_low,px);
      p.prior_high=fmax(p.prior_high,px);
    }
    if(age>=300000&&!p.ready) {
      p.move15=bps(mid,p.mid15);p.move60=bps(mid,m60);
      p.prior4=bps(m60,px);p.prior14=bps(m60,t->mid[t->first]);
      p.location=hi>lo?2*(mid-lo)/(hi-lo)-1:0;
      p.ready=true;
    }
  }
  return p;
}

const char *n_crypto_setup_name(NCryptoSetup setup) {
  switch(setup) {
    case N_PULLBACK:return "Pullback recovery";
    case N_MOMENTUM:return "Momentum continuation";
    case N_RANGE_REVERSAL:return "Range reversal";
    default:return "Wait";
  }
}

/* The final minute confirms direction. Its quotes never set the earlier
   trading range or manufacture a breakout level. All prices are midpoints. */
const char *n_crypto_setup(const NEngine *e,int g,int side,const NFeatures *f,NPolicy *policy,NCryptoSetup *setup) {
  *setup=N_WAIT;
  if(g<0||g>=3||!e->assets[g].valid||!f->sampled_ms||e->now_ms-f->sampled_ms>5000)
    return "Building 15-minute crypto history";
  const NAsset *a=&e->assets[g];
  double cost=n_crypto_cost(e,g),trend=side*n_crypto_trend(e,g);
#ifdef NOVA_CRYPTO_AUDIT
  if(e->trend_only||e->resume_only) {
    if(trend<2*cost)return "15-minute trend below twice trading costs";
    if(f->range_bps<cost)return "60-second range below trading costs";
    if(e->trend_only)return NULL;
  }
#endif
  if(f->range_bps<cost)return "60-second range below trading costs";
  NCryptoPath p=n_crypto_path(e,g);
  if(!p.ready)return "Building 15-minute crypto history";
  double flow=side*a->flow,move=side*p.move60,eff=side*f->efficiency;
  NCryptoSetup mode;
  if(trend>=2*cost&&side*p.prior4<=cost*.5) {
    if(side*p.prior14<cost)return "Crypto trend started too recently";
    if(move<cost||eff<.5)return "Crypto recovery too weak or choppy";
    if(flow<-.5)return "Opposing crypto taker flow";
    mode=N_PULLBACK;
  } else if(trend>=2*cost) {
#ifdef NOVA_CRYPTO_AUDIT
    if(e->resume_only)return "Waiting for crypto trend to pause";
#endif
    if(trend<3*cost||side*p.prior14<2*cost)return "Waiting for crypto trend to pause";
    if(move<cost||move>2*cost||eff<.5||flow<.5||side*p.move15>.75*cost)
      return "Waiting for confirmed crypto momentum";
    /* An isolated last-quote spike cannot establish continuation. */
    if(side>0?p.mid15<=p.prior_high:p.mid15>=p.prior_low)return "Waiting for sustained crypto breakout";
    mode=N_MOMENTUM;
  } else {
    if(fabs(p.prior14)>=cost||fabs(trend)>=2*cost)return "No aligned trend or sideways crypto range";
    double width=p.prior_high-p.prior_low;
    if(width<=0||bps(p.prior_high,p.prior_low)<4*cost)return "Crypto range too narrow";
    double edge=side>0?p.range_start-p.prior_low:p.prior_high-p.range_start;
    double center=(p.prior_low+p.prior_high)*.5;
    if(edge>width*.2||side*bps(center,a->mid)<cost)return "Crypto range lacks reversal room";
    if(move<cost*.75||eff<.35||flow<.25)return "Waiting for crypto range reversal";
    mode=N_RANGE_REVERSAL;
  }
  if(side*p.location<.5||side*p.move15<f->noise_bps)return "Crypto recovery fading";
  *setup=mode;
  if(policy)snprintf(policy->rationale,sizeof(policy->rationale),
    "%s %s | prior 14m %+.1f, prior 4m %+.1f, 60s %+.1f, 15s %+.1f bps | efficiency %+.2f, location %+.2f",
    side>0?"Long":"Short",n_crypto_setup_name(mode),p.prior14,p.prior4,p.move60,p.move15,f->efficiency,p.location);
  return NULL;
}

const char *n_crypto_gain_exit(const NEngine *e,int g,double net) {
  if(g<0||g>=3)return NULL;
  const NTradeMeta *m=&e->ext.trades[g];
  const NRuleTotals *t=&e->crypto_rule_totals[g];
  if(!t->open||(strcmp(t->entry.reason,N_CRYPTO_ENTRY_RULE)&&strcmp(t->entry.reason,N_CRYPTO_RESUME_RULE))||
     m->mfe_bps<m->cost_bps||net<=0||net>m->mfe_bps*.5)return NULL;
  NCryptoPath p=n_crypto_path(e,g);
  int side=e->positions[g].side;
  if(p.ready&&side*p.move15 < -e->ext.features[g].noise_bps&&side*p.location<0)
    return "Crypto recovery faded";
  return NULL;
}
