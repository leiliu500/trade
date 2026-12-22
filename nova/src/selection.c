#include "nova.h"
#include <math.h>
#include <string.h>

void n_selection_init(NContractSelection *s) {
  memset(s,0,sizeof(*s));
  for(int side=0;side<2;side++)for(int k=0;k<4;k++)s->near_rank[side][k]=s->target_rank[side][k]=INFINITY;
}
static void insert(NAsset assets[4],double ranks[4],const NAsset *a,double rank) {
  for(int k=0;k<4;k++)if(!strcmp(assets[k].symbol,a->symbol))return;
  for(int k=0;k<4;k++)if(rank<ranks[k]||(rank==ranks[k]&&strcmp(a->symbol,assets[k].symbol)<0)) {
    for(int j=3;j>k;j--){assets[j]=assets[j-1];ranks[j]=ranks[j-1];}
    assets[k]=*a;ranks[k]=rank;return;
  }
}
void n_selection_add(NContractSelection *s,const NAsset *a,double underlying,uint64_t now) {
  if(a->kind!=OPTION||a->group<3||a->group>4||(a->direction!=1&&a->direction!=-1)||
      !a->eligible||!*a->symbol||a->expiry_ms<=now||!isfinite(underlying)||underlying<=0||
      !isfinite(a->strike)||a->strike<=0)return;
  int side=a->direction<0;double dte=(double)(a->expiry_ms-now)/86400000;
  double distance=fabs(a->strike/underlying-1);
  insert(s->near[side],s->near_rank[side],a,dte*.01+distance);
  insert(s->target[side],s->target_rank[side],a,fabs(dte-(a->group==3?3:4))*.01+distance);
}
static bool append(NAsset out[8],unsigned *count,const NAsset *a) {
  if(!*a->symbol)return false;
  for(unsigned i=0;i<*count;i++)if(!strcmp(out[i].symbol,a->symbol))return false;
  out[(*count)++]=*a;return true;
}
unsigned n_selection_finish(const NContractSelection *s,NAsset out[8]) {
  unsigned count=0;
  for(int side=0;side<2;side++) {
    unsigned start=count;
    /* Keep near-expiry liquidity choices and actual target-horizon candidates.
       De-duplicate overlaps; fill a sparse pool from the remaining candidates. */
    for(int k=0;k<2;k++)append(out,&count,&s->near[side][k]);
    for(int k=0;k<4&&count-start<4;k++)append(out,&count,&s->target[side][k]);
    for(int k=0;k<4&&count-start<4;k++)append(out,&count,&s->near[side][k]);
  }
  return count;
}
