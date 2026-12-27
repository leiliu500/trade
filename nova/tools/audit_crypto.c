/* Offline, deterministic comparisons on ordered sampled Kraken books.
   The same n_quote path prices the control and every alternative. No network,
   policy requests or writes to a trading account. See analyze_crypto.py. */
#include "nova.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BASE, RECHECK, RANGE, TREND, COUNTERTREND, SLOW_REENTRY, EARLY, PATIENT, RUNNER,
       TREND_LOCK, TREND_PATIENT, COMBINED, SELECTIVE, RESUMPTION, ADAPTIVE, CASES };
static const char *names[CASES]={"v3","recheck","range","trend","countertrend","cooldown",
  "early_lock","patient","runner","trend_lock","trend_patient","combined","selective","resumption","adaptive"};
static NEngine cases[CASES];
static uint64_t entries[3][N_SETUPS];
typedef struct {
  uint64_t seq,at;
  char symbol[32];
  double source,bid,ask,bq,aq,flow,features[3];
} Quote;
typedef struct {uint64_t at;double mid;} Point;
static Point path[3][1024];
static unsigned count[3];

static void apply_quote(NEngine *e,int g,const Quote *q) {
  NAsset *a=&e->assets[g];
  /* Stored flow is already decayed at receipt. Undo the single decay that
     n_quote will apply, without pretending to reconstruct individual trades. */
  if(a->valid&&q->at-a->recv_ms<=120000)
    a->flow=q->flow*exp((q->at-a->recv_ms)/20000.);
  n_quote(e,g,q->bid,q->ask,q->bq,q->aq,(uint64_t)q->source,q->at);
}

static double trend_bps(int g,uint64_t at,double mid) {
  unsigned n=count[g];
  if(n&&at-path[g][(n-1)%1024].at>5000)n=0;
  path[g][n%1024]=(Point){at,mid};
  count[g]=n+1;
  if(!n)return 0;
  for(unsigned k=n;k>0&&n-k<1023;k--) {
    Point p=path[g][(k-1)%1024];
    if(at-p.at>=900000)return 10000*log(mid/p.mid);
  }
  return 0;
}

static void step(int mode,int g,const Quote *q,double trend) {
  NEngine *e=&cases[mode];
  if(mode>=SELECTIVE){apply_quote(e,g,q);return;}
  NPosition *p=&e->positions[g];
  const bool aligned=mode==TREND||mode==TREND_LOCK||mode==TREND_PATIENT||mode==COMBINED;
  const bool patient=mode==PATIENT||mode==TREND_PATIENT||mode==COMBINED;
  const bool early=mode==EARLY||mode==TREND_LOCK||mode==COMBINED;
  const NFeatures *f=&cases[BASE].ext.features[g];
  NPolicy policy=n_baseline(g);
  double score=n_signal(&cases[BASE],g,&policy);
  double cost=2*(e->cfg.crypto_fee_bps+e->cfg.slippage_bps)+
              20000*(q->ask-q->bid)/(q->ask+q->bid);
  /* Gate before queuing. Recheck the original side at the fill quote. */
  if((aligned||mode==RECHECK||mode==RANGE||mode==COUNTERTREND)&&p->qty==0) {
    int side=p->pending?p->side:(score>0?1:-1);
    bool allow=side*score>=policy.threshold;
    if(mode==RANGE)allow=allow&&f->range_bps>=cost;
    if(aligned)allow=allow&&side*trend>=2*cost;
    if(mode==COUNTERTREND)allow=allow&&side*trend<=-2*cost;
    if(!allow&&p->pending==1) {
      *p=(NPosition){.asset=-1,.last_close_ms=q->at};
    }
    if(!allow) {
      /* Use the existing cooldown gate for one evaluation only. */
      uint64_t previous=p->last_close_ms;
      p->last_close_ms=q->at;
      apply_quote(e,g,q);
      p->last_close_ms=previous;
      return;
    }
  }
  apply_quote(e,g,q);
  NTradeMeta *m=&e->ext.trades[g];
  if(p->pending==1) {
    m->exits.min_hold_s=patient?600:180;m->exits.reversal_s=patient?90:30;
    if(mode==RUNNER)m->exits.target_cost_multiple=4;
  }
  if(early&&p->qty>0&&!p->pending&&m->mfe_bps>=m->cost_bps*.5) {
    /* Protect half of an earlier net gain. No assumed fill at the trigger. */
    double px=(p->side>0?q->bid:q->ask)*(1-p->side*e->cfg.slippage_bps/10000);
    double net=(px-p->entry)*p->side*p->qty-p->entry_fee-
               px*p->qty*e->cfg.crypto_fee_bps/10000-p->funding;
    if(net*10000/(p->entry*p->qty)<=m->mfe_bps*.5) {
      p->pending=-1;p->intent_ms=q->at;p->due_ms=q->at+e->cfg.fill_delay_ms;
      strcpy(p->exit_reason,"Earlier gain protection");
    }
  }
}

static void results(int mode) {
  NEngine *e=&cases[mode];
  json_object *o=json_object_new_object(),*assets=json_object_new_array();
  uint64_t closed=0,wins=0;
  double net=0,gains=0,losses=0;
  json_object_object_add(o,"case",json_object_new_string(names[mode]));
  json_object_object_add(o,"marked_net",json_object_new_double(e->equity-e->cfg.capital));
  json_object_object_add(o,"drawdown_pct",json_object_new_double(e->max_dd));
  for(int g=0;g<3;g++) {
    const NStats *s=&e->stats[g][0];
    closed+=s->closed;wins+=s->wins;net+=s->net;gains+=s->win_sum;losses+=s->loss_sum;
    json_object *a=json_object_new_object();
    json_object_object_add(a,"symbol",json_object_new_string(n_groups[g]));
    json_object_object_add(a,"entries",json_object_new_int64(s->entries));
    if(mode==ADAPTIVE) {
      json_object *counts=json_object_new_object();
      for(int k=1;k<N_SETUPS;k++)json_object_object_add(counts,n_crypto_setup_name(k),json_object_new_int64(entries[g][k]));
      json_object_object_add(a,"setups",counts);
    }
    json_object_object_add(a,"closed",json_object_new_int64(s->closed));
    json_object_object_add(a,"wins",json_object_new_int64(s->wins));
    json_object_object_add(a,"net",json_object_new_double(s->net));
    json_object_object_add(a,"open",json_object_new_boolean(e->positions[g].qty>0));
    json_object_array_add(assets,a);
  }
  json_object_object_add(o,"closed",json_object_new_int64(closed));
  json_object_object_add(o,"wins",json_object_new_int64(wins));
  json_object_object_add(o,"closed_net",json_object_new_double(net));
  json_object_object_add(o,"gains",json_object_new_double(gains));
  json_object_object_add(o,"losses",json_object_new_double(losses));
  json_object_object_add(o,"win_rate_pct",closed?json_object_new_double(100.*wins/closed):NULL);
  json_object_object_add(o,"mean_net",closed?json_object_new_double(net/closed):NULL);
  if(fabs(net-gains+losses)>1e-7)abort();
  json_object_object_add(o,"assets",assets);
  puts(json_object_to_json_string_ext(o,JSON_C_TO_STRING_PLAIN));json_object_put(o);
}

int main(int argc,char **argv) {
  if(argc!=5){fputs("Usage: audit-nova-crypto quotes.csv start_ms end_ms slippage_bps\n",stderr);return 2;}
  uint64_t start=strtoull(argv[2],NULL,10),end=strtoull(argv[3],NULL,10);
  NConfig cfg;n_defaults(&cfg);cfg.slippage_bps=strtod(argv[4],NULL);
  if(!start||end<=start||!isfinite(cfg.slippage_bps)||cfg.slippage_bps<0||cfg.slippage_bps>100)return 2;
  for(int j=0;j<CASES;j++) {
    n_init(&cases[j],&cfg,start);
    cases[j].legacy_crypto=j<SELECTIVE;
    cases[j].trend_only=j==SELECTIVE;
    cases[j].resume_only=j==RESUMPTION;
    if(!n_configure_daily_risk(&cases[j],10))return 2;
  }
  cases[SLOW_REENTRY].cfg.cooldown_ms=300000;
  FILE *in=fopen(argv[1],"r");if(!in){perror(argv[1]);return 2;}
  char line[1024];if(!fgets(line,sizeof(line),in))return 2;
  uint64_t seq=0,prev=0,observations=0,matched=0;
  while(fgets(line,sizeof(line),in)) {
    Quote q={0};
    if(sscanf(line,"%"SCNu64",%"SCNu64",%31[^,],%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf",
        &q.seq,&q.at,q.symbol,&q.source,&q.bid,&q.ask,&q.bq,&q.aq,&q.flow,
        &q.features[0],&q.features[1],&q.features[2])!=12||q.seq<=seq||q.at<prev||
        !isfinite(q.flow)||fabs(q.flow)>1||!isfinite(q.source)||q.source<=0||q.source>q.at+1000){
      fputs("Unexpected sample format or ordering\n",stderr);return 2;
    }
    seq=q.seq;prev=q.at;
    if(q.at<start)continue;
    if(q.at>=end)break;
    int g=n_find(&cases[BASE],q.symbol);if(g<0||g>=3)return 2;
    /* No backfilling gaps or crossing time windows with pending orders. */
    double trend=trend_bps(g,q.at,(q.ask+q.bid)*.5);
    for(int j=0;j<CASES;j++) {
      NEngine *e=&cases[j];
      if(e->positions[g].pending==1&&q.at-e->positions[g].intent_ms>30000)n_tick(e,q.at);
      uint64_t before=e->stats[g][0].entries;
      step(j,g,&q,trend);
      if(j==ADAPTIVE&&e->stats[g][0].entries>before)entries[g][e->pending_setup[g]]++;
      if(e->invalid||!e->storage_ok)return 2;
    }
    const NFeatures *f=&cases[BASE].ext.features[g];
    bool same=true;
    for(int k=0;k<3;k++)if(fabs(f->features[k]-q.features[k])>1e-6)same=false;
    matched+=same;observations++;
  }
  if(ferror(in)||!observations)return 2;
  fclose(in);
  printf("{\"samples\":%"PRIu64",\"matching_features\":%"PRIu64"}\n",observations,matched);
  for(int j=0;j<CASES;j++)results(j);
  return 0;
}
