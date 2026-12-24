/* One session of ordered NOVA SPY stock and option samples on stdin.
   Diagnostic only. No trade tape, inter-sample fills or AI allocation.
   --wrap is linked only into this binary, never into the paper service. */
#include "nova.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static NEngine engine;
static double recorded[3];

void __real_n_features(NEngine *e,int g,bool reset);
void __wrap_n_features(NEngine *e,int g,bool reset) {
  __real_n_features(e,g,reset);
  NFeatures *f=&e->ext.features[g];
  memcpy(f->features,recorded,sizeof(recorded));
  /* The archive retains anchor side through the raw acceptance sign, not
     absolute trade VWAP. Encode only that comparison, abstaining at zero.
     This approximation is valid only for rules comparing the side. */
  double mid=e->assets[g].mid;
  f->anchor=recorded[0]==0?mid:nextafter(mid,recorded[0]>0?0:INFINITY);
}

static int instrument(const char *s) {
  if(strncmp(s,"SPY",3))return -1;
  int i=n_find(&engine,s);
  if(i>=0)return i;
  if(strlen(s)!=18||(s[9]!='C'&&s[9]!='P')||
     strspn(s+3,"0123456789")!=6||strspn(s+10,"0123456789")!=8)return -1;
  struct tm date={0};char expiry[7]={0};memcpy(expiry,s+3,6);
  if(!strptime(expiry,"%y%m%d",&date))return -1;
  date.tm_hour=21; /* Match catalog.c */
  NAsset a={.kind=OPTION,.group=3,.direction=s[9]=='C'?1:-1,
    .strike=atof(s+10)/1000,.expiry_ms=(uint64_t)timegm(&date)*1000};
  strcpy(a.symbol,s);
  return n_contract(&engine,&a);
}

static bool step(json_object *r,uint64_t day) {
  int i=instrument(n_string(r,"symbol"));
  uint64_t now=(uint64_t)n_number(r,"recv_ms");
  if(i<0||now<engine.now_ms||now/86400000!=day)return false;
  if(i==3) {
    json_object *v=n_member(r,"features");
    if(!json_object_is_type(v,json_type_array)||json_object_array_length(v)!=3)return false;
    for(int k=0;k<3;k++) {
      json_object *x=json_object_array_get_idx(v,k);
      if(!json_object_is_type(x,json_type_double)&&!json_object_is_type(x,json_type_int))return false;
      recorded[k]=json_object_get_double(x);
      if(!isfinite(recorded[k])||fabs(recorded[k])>1)return false;
    }
  }
  engine.calendar_checked_ms=now;
  n_tick(&engine,now);
  n_quote(&engine,i,n_number(r,"bid"),n_number(r,"ask"),n_number(r,"bid_qty"),
          n_number(r,"ask_qty"),(uint64_t)n_number(r,"source_ms"),now);
  return !engine.invalid&&engine.storage_ok;
}

int main(int argc,char **argv) {
  if(argc!=3){fputs("Usage: audit-nova-spy OPEN_MS CLOSE_MS < session.jsonl\n",stderr);return 2;}
  uint64_t open=strtoull(argv[1],NULL,10),close=strtoull(argv[2],NULL,10),day=open/86400000;
  if(!open||close<=open||close/86400000!=day)return 2;
  NConfig cfg;n_defaults(&cfg);n_init(&engine,&cfg,day*86400000);
  if(!n_configure_daily_risk(&engine,10))return 2;
  engine.market_open_ms=open;engine.market_close_ms=close;
  char *line=NULL;size_t cap=0;
  while(getline(&line,&cap,stdin)>0) {
    json_object *r=json_tokener_parse(line);
    bool ok=r&&step(r,day);json_object_put(r);
    if(!ok){fprintf(stderr,"Invalid sample after %llu quotes\n",(unsigned long long)engine.ticks);free(line);return 2;}
  }
  free(line);
  if(ferror(stdin)||!engine.assets[3].valid||!engine.assets[5].valid||!n_rule_totals_valid(&engine))return 2;
  const NStats *s=&engine.stats[3][0];
  printf("{\"scope\":\"sampled SPY diagnostic\",\"samples\":%llu,\"closed\":%llu,"
         "\"wins\":%llu,\"net\":%.6f,\"marked_net\":%.6f,\"open_qty\":%.0f,\"pending\":%d}\n",
         (unsigned long long)engine.ticks,(unsigned long long)s->closed,(unsigned long long)s->wins,
         s->net,engine.equity-engine.cfg.capital,engine.positions[3].qty,engine.positions[3].pending);
  return 0;
}
