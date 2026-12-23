#include "nova.h"
#include <math.h>
#include <string.h>
static double bounded(double x) { return fmax(-1, fmin(1,x)); }
const char *n_feature_name(int g,int k) {
  static const char *names[3][3]={{"Cost-scaled displacement","Path persistence","Taker-flow response"},
    {"Anchor acceptance","Anchor reclaim","Range rejection"},
    {"Range expansion","Directional efficiency","Pullback resumption"}};
  return names[g<3?0:g-2][k];
}
NPolicy n_baseline(int g) {
  static const double weights[5][3]={{.50,.35,.15},{.45,.35,.20},{.40,.35,.25},{.50,.30,.20},{.45,.35,.20}};
  NPolicy p={.threshold=.25,.revision=1};memcpy(p.weights,weights[g],sizeof(p.weights));
  strcpy(p.model,"C specialist v3");return p;
}
NExitPolicy n_exit_defaults(int g) {
  return (NExitPolicy){.min_hold_s=g<3?600:g==3?120:180,.reversal_s=g<3?90:g==3?20:30,.target_cost_multiple=g<3?2.5:2};
}
double n_feature_score(const NFeatures *features,const NPolicy *p) {
  const double *f=features->features;
  return bounded(p->weights[0]*f[0]+p->weights[1]*f[1]+p->weights[2]*f[2]);
}
double n_signal(const NEngine *e,int g,const NPolicy *p) {
  return n_feature_score(&e->ext.features[g],p);
}
double n_crypto_cost(const NEngine *e,int g) {
  const NAsset *a=&e->assets[g];
  return 2*(e->cfg.crypto_fee_bps+e->cfg.slippage_bps)+(a->ask-a->bid)/a->mid*10000;
}
/* Sample once per elapsed second. Retain the latest observation at or before
   the cutoff, plus all newer points. Gaps cannot create a trend. */
static void observe_trend(NCryptoTrend *t,uint64_t now,double mid) {
  if(t->count) {
    uint64_t last=t->at[(t->first+t->count-1)%N_TREND_POINTS];
    if(now-last>5000)t->count=t->first=0;
  }
  while(t->count>1&&now-t->at[(t->first+1)%N_TREND_POINTS]>=N_CRYPTO_TREND_MS) {
    t->first=(t->first+1)%N_TREND_POINTS;t->count--;
  }
  unsigned i=(t->first+t->count++)%N_TREND_POINTS;
  t->at[i]=now;t->mid[i]=mid;
}
double n_crypto_trend(const NEngine *e,int g) {
  const NCryptoTrend *t=&e->trend[g];
  if(!t->count||e->now_ms-t->at[t->first]<N_CRYPTO_TREND_MS)return 0;
  return log(e->assets[g].mid/t->mid[t->first])*10000;
}
const char *n_crypto_entry_block(const NEngine *e,int g,int side,const NFeatures *f) {
  const NCryptoTrend *t=&e->trend[g];
  if(!t->count||!e->assets[g].valid||e->now_ms-f->sampled_ms>5000||
     e->now_ms-t->at[t->first]<N_CRYPTO_TREND_MS)return "Building 15-minute crypto history";
  double cost=n_crypto_cost(e,g);
  if(side*n_crypto_trend(e,g)<2*cost)return "15-minute trend below twice trading costs";
  if(f->range_bps<cost)return "60-second range below trading costs";
  return NULL;
}
/* Entry-only QQQ confirmation, shared by both agents and repeated at fill.
   Use observed history only; quote bursts cannot manufacture elapsed evidence.
   These fixed research defaults are not a calibrated profitability estimate. */
const char *n_qqq_entry_block(const NEngine *e,int direction) {
  const NFeatures *f=&e->ext.features[4];const NAsset *a=&e->assets[4];
  if(!a->valid||!f->sampled_ms||e->now_ms<f->sampled_ms||e->now_ms-f->sampled_ms>2000)
    return "QQQ sampled path stale";
  uint64_t count=f->count<N_PATH?f->count:N_PATH,first_ms=0,last_ms=0;
  double first=0,prior=0;unsigned observations=0;
  for(uint64_t k=f->count-count;k<f->count;k++) {
    unsigned i=k%N_PATH;uint64_t at=f->times[i];
    if(at>e->now_ms||e->now_ms-at>60000)continue;
    if(last_ms&&at-last_ms>5000){observations=0;first_ms=0;first=prior=0;}
    if(!observations){first=f->prices[i];first_ms=at;}
    last_ms=at;observations++;
    if(e->now_ms-at>=5000)prior=f->prices[i];
  }
  if(observations<20||!first_ms||last_ms-first_ms<20000||prior<=0||first<=0)
    return "QQQ needs observed path warmup";
  if(direction*f->features[1]<.20)return "QQQ direction too noisy";
  double noise=fmax(2,f->noise_bps),spread=(a->ask-a->bid)/a->mid*10000;
  double established=direction*log(prior/first)*10000;
  if(established<fmax(noise,spread))return "QQQ move not sustained";
  if(direction*log(a->mid/prior)*10000 < -noise)return "QQQ setup retracing";
  return NULL;
}
/* One observation per elapsed second: quote frequency cannot multiply evidence.
   Gaps are not interpolated; sparse paths are explicitly observable. */
static void compute_features(NEngine *e,int g,bool reset,NFeatures *f,bool preview) {
  const NAsset *a=&e->assets[g];
  if(reset) {
    if(g<3)e->trend[g].count=e->trend[g].first=0;
    uint64_t session=f->session_ms,observed=f->observed_ms;
    double volume=f->volume,turnover=f->turnover,qs=f->quote_sum,qc=f->quote_count;
    double oh=f->opening_high,ol=f->opening_low;
    memset(f,0,sizeof(*f));f->session_ms=session;f->observed_ms=observed;
    f->volume=volume;f->turnover=turnover;f->quote_sum=qs;f->quote_count=qc;
    f->opening_high=oh;f->opening_low=ol;f->partial_session=true;
  }
  if(g>=3&&e->market_open_ms&&f->session_ms!=e->market_open_ms) {
    memset(f,0,sizeof(*f));f->session_ms=e->market_open_ms;
  }
  if(g>=3&&(e->now_ms<e->market_open_ms||e->now_ms>=e->market_close_ms)) {
    memset(f->features,0,sizeof(f->features));return;
  }
  if(!preview&&f->sampled_ms&&e->now_ms-f->sampled_ms<1000)return;
  double dt=f->sampled_ms?(double)(e->now_ms-f->sampled_ms)/1000:1;
  if(!f->observed_ms) {f->observed_ms=e->now_ms;f->partial_session=g>=3&&e->now_ms>e->market_open_ms+5000;}
  bool regular=g<3||(e->now_ms>=e->market_open_ms&&e->now_ms<e->market_close_ms);
  if(regular) {
    f->quote_sum+=a->mid;f->quote_count++;
    if(g>=3&&e->now_ms<e->market_open_ms+300000) {
      f->opening_high=fmax(f->opening_high,a->mid);
      f->opening_low=f->opening_low?fmin(f->opening_low,a->mid):a->mid;
    }
  }
  f->anchor=f->volume>0?f->turnover/f->volume:f->quote_count?f->quote_sum/f->quote_count:a->mid;
  double first=a->mid,previous=a->mid,recent=a->mid,hi=a->mid,lo=a->mid,path=0,sq=0;
  unsigned n=0;uint64_t first_ms=e->now_ms,prev_ms=0;
  uint64_t count=f->count<N_PATH?f->count:N_PATH;
  for(uint64_t k=f->count-count;k<f->count;k++) {
    unsigned i=k%N_PATH;
    if(e->now_ms-f->times[i]>60000)continue;
    double px=f->prices[i];
    if(!n) {first=previous=px;first_ms=f->times[i];hi=lo=px;}
    else {double step=log(px/previous)*10000;path+=fabs(step);sq+=step*step/fmax(1,(double)(f->times[i]-prev_ms)/1000);}
    previous=px;prev_ms=f->times[i];hi=fmax(hi,px);lo=fmin(lo,px);n++;
    if(e->now_ms-f->times[i]>=5000)recent=px;
  }
  double step=log(a->mid/previous)*10000;path+=fabs(step);
  sq+=step*step/fmax(1,dt);
  double move=log(a->mid/first)*10000, short_move=log(a->mid/recent)*10000;
  f->noise_bps=fmax(.5,sqrt(sq/fmax(1,n))*sqrt(10));
  f->range_bps=(fmax(hi,a->mid)/fmin(lo,a->mid)-1)*10000;
  f->efficiency=path>0?bounded(move/path):0;
  double noise=fmax(2,f->noise_bps), strength=fmin(1,f->range_bps/noise);
  if(g<3) {
    if(!preview)observe_trend(&e->trend[g],e->now_ms,a->mid);
    double costs=n_crypto_cost(e,g);
    double scale=fmax(4,costs), evidence=fmin(1,f->range_bps/scale);
    f->features[0]=tanh(move/scale);
    f->features[1]=f->efficiency*evidence;
    /* Flow helps only with observed price response; static book pressure cannot open a position. */
    f->features[2]=bounded(a->flow)*evidence;
  } else if(g==3) {
    double distance=(a->mid/f->anchor-1)*10000;
    f->reclaim*=exp(-dt/45);
    if((previous-f->anchor)*(a->mid-f->anchor)<0)f->reclaim=tanh(short_move/noise);
    f->features[0]=tanh(distance/noise)*fabs(f->efficiency);
    f->features[1]=f->reclaim;
    double range=fmax(hi-lo,a->mid*noise/10000), location=fmax(0,fmin(1,(a->mid-lo)/range));
    f->features[2]=bounded((short_move>0?(1-location): -location)*fabs(tanh(short_move/noise)));
  } else {
    double break_bps=(a->mid>hi?(a->mid/hi-1):a->mid<lo?(a->mid/lo-1):0)*10000;
    f->features[0]=tanh(break_bps/noise*3);
    f->features[1]=f->efficiency*strength;
    double pullback=move>0?(hi/a->mid-1)*10000:(a->mid/lo-1)*10000;
    f->features[2]=(move*short_move>0?tanh(short_move/noise)*exp(-fmax(0,pullback)/(noise*3)):0);
  }
  if(n<2||e->now_ms-first_ms<2000)memset(f->features,0,sizeof(f->features));
  unsigned slot=f->count++%N_PATH;f->prices[slot]=a->mid;f->times[slot]=e->now_ms;f->sampled_ms=e->now_ms;
}
void n_features(NEngine *e,int g,bool reset) {
  compute_features(e,g,reset,&e->ext.features[g],false);
}
/* A fill can arrive between one-second samples. Include that book without
   advancing any of the evidence windows or overwriting the intent record. */
void n_crypto_fill_features(NEngine *e,int g,NFeatures *preview) {
  *preview=e->ext.features[g];
  if(preview->sampled_ms!=e->now_ms)compute_features(e,g,false,preview,true);
}
