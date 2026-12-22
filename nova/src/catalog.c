#include "nova.h"
#include <curl/curl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static void date_at(uint64_t ms,char out[16]) {
  time_t t=(time_t)(ms/1000);struct tm tm;gmtime_r(&t,&tm);strftime(out,16,"%Y-%m-%d",&tm);
}
static void clock_refresh(NCatalog *c) {
  long status;json_object *o=n_get("https://paper-api.alpaca.markets/v2/clock",&status);
  if(o) {
    uint64_t now=n_wall();bool open=json_object_get_boolean(n_member(o,"is_open"));
    uint64_t close=open?n_timestamp(n_member(o,"next_close")):0;
    if(!open) {c->market_open_ms=n_timestamp(n_member(o,"next_open"));c->market_close_ms=0;c->checked_ms=now;}
    else if(c->market_close_ms==close&&c->market_open_ms&&c->market_open_ms<now)c->checked_ms=now;
    else {
      /* Calendar hours are Eastern. Subtract the same-day open-to-close duration
         from the timezone-qualified clock close; this handles DST and early closes. */
      char day[16],url[256];date_at(close,day);
      snprintf(url,sizeof(url),"https://paper-api.alpaca.markets/v2/calendar?start=%s&end=%s",day,day);
      json_object *calendar=n_get(url,&status);
      if(json_object_is_type(calendar,json_type_array)&&json_object_array_length(calendar)==1) {
        json_object *row=json_object_array_get_idx(calendar,0);int oh,om,ch,cm;
        if(!strcmp(n_string(row,"date"),day)&&sscanf(n_string(row,"open"),"%d:%d",&oh,&om)==2&&
          sscanf(n_string(row,"close"),"%d:%d",&ch,&cm)==2&&oh>=0&&oh<24&&ch>=0&&ch<24&&om>=0&&om<60&&cm>=0&&cm<60&&ch*60+cm>oh*60+om) {
          c->market_open_ms=close-(uint64_t)((ch-oh)*60+cm-om)*60000;
          c->market_close_ms=close;c->checked_ms=now;
        }
      }
      json_object_put(calendar);
    }
    json_object_put(o);
  }
}
static bool discover(NCatalog *c,int g) {
  char url[2048],min_date[16],max_date[16];long status;
  snprintf(url,sizeof(url),"https://data.alpaca.markets/v2/stocks/%s/quotes/latest?feed=iex",n_groups[g]);
  json_object *quote=n_get(url,&status);if(!quote)return false;
  json_object *q=n_member(quote,"quote");double bid=n_number(q,"bp"),ask=n_number(q,"ap");
  double mid=bid>0&&ask>=bid&&ask/bid<1.05?(bid+ask)/2:0;
  json_object_put(quote);
  /* IEX can publish a one-sided closing quote. Use a trade only for discovery,
     never as a substitute for an executable quote in the decision engine. */
  if(mid<=0) {
    snprintf(url,sizeof(url),"https://data.alpaca.markets/v2/stocks/%s/trades/latest?feed=iex",n_groups[g]);
    json_object *trade=n_get(url,&status);if(!trade)return false;
    mid=n_number(n_member(trade,"trade"),"p");json_object_put(trade);
  }
  if(!isfinite(mid)||mid<=0)return false;
  uint64_t now=n_wall();date_at(now+86400000,min_date);date_at(now+7*86400000ULL,max_date);
  NAsset selected[2][4]={0};double ranks[2][4];
  for(int s=0;s<2;s++)for(int k=0;k<4;k++)ranks[s][k]=1e30;
  char token[1024]="";bool complete=false;
  for(int page=0;page<20;page++) {
    CURL *curl=curl_easy_init();if(!curl)return false;
    char *escaped=curl_easy_escape(curl,token,0);
    if(!escaped){curl_easy_cleanup(curl);return false;}
    snprintf(url,sizeof(url),"https://paper-api.alpaca.markets/v2/options/contracts?underlying_symbols=%s&root_symbol=%s&status=active&expiration_date_gte=%s&expiration_date_lte=%s&strike_price_gte=%.2f&strike_price_lte=%.2f&limit=1000&page_token=%s",
      n_groups[g],n_groups[g],min_date,max_date,mid*.97,mid*1.03,escaped);
    curl_free(escaped);curl_easy_cleanup(curl);
    json_object *o=n_get(url,&status);if(!o)return false;
    json_object *arr=n_member(o,"option_contracts");
    if(!json_object_is_type(arr,json_type_array)){json_object_put(o);return false;}
    for(size_t j=0;j<json_object_array_length(arr);j++) {
      json_object *v=json_object_array_get_idx(arr,j);
      const char *sym=n_string(v,"symbol"),*type=n_string(v,"type"),*expiry=n_string(v,"expiration_date");
      double strike=n_number(v,"strike_price"),size=n_number(v,"size");
      size_t root=strlen(n_groups[g]);
      if(strlen(sym)!=root+15||strncmp(sym,n_groups[g],root)||!json_object_get_boolean(n_member(v,"tradable"))||
          size!=100||!isfinite(strike)||strike<=0||strlen(expiry)!=10||
          (strcmp(type,"call")&&strcmp(type,"put")))continue;
      char stamp[40];snprintf(stamp,sizeof(stamp),"%sT21:00:00Z",expiry);
      json_object *date=json_object_new_string(stamp);uint64_t ex=n_timestamp(date);json_object_put(date);
      if(ex<=now)continue;
      int side=!strcmp(type,"put");
      double rank=(double)(ex-now)/86400000*.01+fabs(strike/mid-1);
      for(int k=0;k<4;k++)if(rank<ranks[side][k]) {
        for(int p=3;p>k;p--){ranks[side][p]=ranks[side][p-1];selected[side][p]=selected[side][p-1];}
        ranks[side][k]=rank;
        NAsset *a=&selected[side][k];memset(a,0,sizeof(*a));
        snprintf(a->symbol,32,"%s",sym);a->kind=OPTION;a->group=g;a->direction=side?-1:1;
        a->strike=strike;a->expiry_ms=ex;a->eligible=true;break;
      }
    }
    const char *next=n_string(o,"next_page_token");
    if(strlen(next)>=sizeof(token)){json_object_put(o);return false;}
    snprintf(token,sizeof(token),"%s",next);json_object_put(o);
    if(!*token){complete=true;break;}
  }
  if(!complete)return false;
  unsigned before=c->count;
  for(int s=0;s<2;s++)for(int k=0;k<4;k++)if(*selected[s][k].symbol&&c->count<32)c->contracts[c->count++]=selected[s][k];
  return c->count>before;
}
void *n_catalog_worker(void *arg) {
  (void)arg;uint64_t next_clock=0,next_catalog=0;NCatalog local={0};
  while(!atomic_load(&nr.workers_stop)) {
    uint64_t now=n_wall();
    if(nr.credentials&&now>=next_clock){clock_refresh(&local);next_clock=now+30000;}
    if(nr.credentials&&now>=next_catalog) {
      NCatalog next=local;next.count=0;bool all=true;
      for(int g=3;g<5;g++) {
        NCatalog found={0};bool ok=discover(&found,g);all=all&&ok;
        if(ok)for(unsigned i=0;i<found.count&&next.count<32;i++)next.contracts[next.count++]=found.contracts[i];
        else for(unsigned i=0;i<local.count&&next.count<32;i++)if(local.contracts[i].group==g)next.contracts[next.count++]=local.contracts[i];
      }
      local=next;local.revision++;
      snprintf(local.status,128,"%u contracts; %s",local.count,all?"SPY and QQQ discovery complete; indicative feed":"one root needs retry; other root remains independent");
      next_catalog=now+(all?300000:60000);
    }
    pthread_mutex_lock(&nr.mu);nr.catalog=local;pthread_mutex_unlock(&nr.mu);
    usleep(250000);
  }
  return NULL;
}
