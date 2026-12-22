#include "nova.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
uint64_t n_timestamp(json_object *v) {
  if(!v)return 0;
  if(json_object_is_type(v,json_type_int)) {int64_t t=json_object_get_int64(v);return t>0?(uint64_t)t:0;}
  if(!json_object_is_type(v,json_type_string))return 0;
  const char *s=json_object_get_string(v); struct tm tm={0};
  char *end=strptime(s,"%Y-%m-%dT%H:%M:%S",&tm); if(!end)return 0;
  unsigned ms=0;
  if(*end=='.') {end++;int digits=0;while(*end>='0'&&*end<='9'){if(digits<3)ms=ms*10+(*end-'0');digits++;end++;}if(!digits)return 0;while(digits++<3)ms*=10;}
  int offset=0;
  if(*end=='Z'&&end[1]==0){} else if((*end=='+'||*end=='-')&&strlen(end)==6) {
    int hh,mm;char extra;
    if(sscanf(end+1,"%2d:%2d%c",&hh,&mm,&extra)!=2||hh>23||mm>59)return 0;
    offset=(hh*60+mm)*60*(*end=='+'?1:-1);
  } else return 0;
  time_t t=timegm(&tm); if(t<=0)return 0;
  return (uint64_t)(t-offset)*1000+ms;
}
int n_feed(NEngine *e,json_object *messages,uint64_t recv) {
  bool array=json_object_is_type(messages,json_type_array);
  size_t count=array?json_object_array_length(messages):1; int processed=0;
  if(count>10000)return -1;
  for(size_t k=0;k<count;k++) {
    json_object *o=array?json_object_array_get_idx(messages,k):messages;
    const char *type=n_string(o,"T"); int i=n_find(e,n_string(o,"S"));
    if(i<3)continue; /* Alpaca is exclusively SPY/QQQ and their options. */
    uint64_t at=n_timestamp(n_member(o,"t"));
    if(!strcmp(type,"q")) {
      n_quote(e,i,n_number(o,"bp"),n_number(o,"ap"),n_number(o,"bs"),n_number(o,"as"),at,recv);processed++;
    } else if(!strcmp(type,"t"))n_trade(e,i,n_number(o,"p"),n_number(o,"s"),at);
  }
  return processed;
}
int n_kraken_feed(NEngine *e,json_object *message,uint64_t recv) {
  const char *channel=n_string(message,"channel"),*type=n_string(message,"type");
  json_object *arr=n_member(message,"data");
  if(!json_object_is_type(arr,json_type_array)||json_object_array_length(arr)>10000)return 0;
  bool quote=!strcmp(channel,"ticker"),trade=!strcmp(channel,"trade");
  if(!quote&&!trade)return 0;
  if(trade&&!strcmp(type,"snapshot"))return 0;
  int count=0;
  for(size_t k=0;k<json_object_array_length(arr);k++) {
    json_object *v=json_object_array_get_idx(arr,k);int i=n_find(e,n_string(v,"symbol"));
    if(i<0||i>=3)continue;
    uint64_t at=n_timestamp(n_member(v,"timestamp"));
    if(quote) {
      n_quote(e,i,n_number(v,"bid"),n_number(v,"ask"),n_number(v,"bid_qty"),n_number(v,"ask_qty"),at,recv);count++;
    } else {
      NAsset *a=&e->assets[i];double qty=n_number(v,"qty"),price=n_number(v,"price");
      json_object *idv=n_member(v,"trade_id");int64_t id=json_object_get_int64(idv);
      const char *s=n_string(v,"side");int side=!strcmp(s,"buy")?1:!strcmp(s,"sell")?-1:0;
      if(!json_object_is_type(idv,json_type_int)||id<=0||(uint64_t)id<=a->trade_id||!side||
          !isfinite(qty)||qty<=0||qty>1e12||!isfinite(price)||price<=0||!at||at>recv+1000||
          (at<recv&&recv-at>5000)||!a->valid||recv<a->recv_ms||recv-a->recv_ms>5000)continue;
      double weight=fmin(.5,qty/fmax(1e-8,a->bq+a->aq));
      a->flow=(1-weight)*a->flow+weight*side;a->trade_id=(uint64_t)id;a->trade_ms=at;a->last_trade=price;
    }
  }
  return count;
}
