#define _XOPEN_SOURCE 700
#include "perp.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <time.h>

static size_t receive(void *ptr,size_t size,size_t nmemb,void *arg) {
    Buffer *b=arg; if(size&&nmemb>SIZE_MAX/size)return 0; size_t n=size*nmemb;
    if(n>MAX_BODY-b->used)return 0;
    if(b->used+n+1>b->cap) {size_t cap=b->used+n+1;char *p=realloc(b->data,cap);if(!p)return 0;b->data=p;b->cap=cap;}
    memcpy(b->data+b->used,ptr,n);b->used+=n;b->data[b->used]=0;return n;
}
int http_json(CURL *curl, Buffer *b,const char *url,const char *post,
              struct curl_slist *headers,long timeout_ms,char *error,size_t cap) {
    b->used=0;if(b->data)b->data[0]=0;
    curl_easy_reset(curl);
    curl_easy_setopt(curl,CURLOPT_URL,url);
    curl_easy_setopt(curl,CURLOPT_PROTOCOLS_STR,"https");
    curl_easy_setopt(curl,CURLOPT_FOLLOWLOCATION,0L);
    curl_easy_setopt(curl,CURLOPT_SSL_VERIFYPEER,1L);
    curl_easy_setopt(curl,CURLOPT_SSL_VERIFYHOST,2L);
    curl_easy_setopt(curl,CURLOPT_NOSIGNAL,1L);
    curl_easy_setopt(curl,CURLOPT_CONNECTTIMEOUT_MS,3000L);
    curl_easy_setopt(curl,CURLOPT_TIMEOUT_MS,timeout_ms);
    curl_easy_setopt(curl,CURLOPT_TCP_NODELAY,1L);
    curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,receive);
    curl_easy_setopt(curl,CURLOPT_WRITEDATA,b);
    curl_easy_setopt(curl,CURLOPT_USERAGENT,"PerpLab/1.0-paper");
    curl_easy_setopt(curl,CURLOPT_HTTPHEADER,headers);
    if(post) curl_easy_setopt(curl,CURLOPT_POSTFIELDS,post);
    CURLcode rc=curl_easy_perform(curl);long code=0;curl_easy_getinfo(curl,CURLINFO_RESPONSE_CODE,&code);
    if(rc!=CURLE_OK||code!=200||!b->used) {snprintf(error,cap,"HTTP %ld: %s",code,curl_easy_strerror(rc));return -1;}
    return 0;
}
int market_init(Market *m) {memset(m,0,sizeof(*m));m->curl=curl_easy_init();return m->curl?0:-1;}
void market_destroy(Market *m) {if(m->curl)curl_easy_cleanup(m->curl);free(m->body.data);memset(m,0,sizeof(*m));}
static bool str_eq(json_object *o,const char *key,const char *expected) {
    json_object *v=NULL;return json_object_object_get_ex(o,key,&v)&&json_object_is_type(v,json_type_string)&&!strcasecmp(json_object_get_string(v),expected);
}
static bool boolean(json_object *o,const char *key,bool *out) {
    json_object *v=NULL;if(!json_object_object_get_ex(o,key,&v)||!json_object_is_type(v,json_type_boolean))return false;
    *out=json_object_get_boolean(v);return true;
}
int instrument_parse(const char *body,const char *symbol,Instrument *i) {
    json_object *root=json_parse_strict(body),*arr=NULL;int rc=-1;
    if(!root||!str_eq(root,"result","success")||!json_object_object_get_ex(root,"instruments",&arr)||!json_object_is_type(arr,json_type_array))goto done;
    for(size_t n=0;n<json_object_array_length(arr);n++) {
        json_object *v=json_object_array_get_idx(arr,n);if(!str_eq(v,"symbol",symbol))continue;
        bool tradeable=false,suspended=true,post_only=true;double precision=0;
        if(strncmp(symbol,"PF_",3)||!str_eq(v,"type","flexible_futures")||
           !boolean(v,"tradeable",&tradeable)||!tradeable||!boolean(v,"suspended",&suspended)||suspended||
           !boolean(v,"postOnly",&post_only)||post_only||
           !json_number(v,"tickSize",&i->tick_size)||i->tick_size<=0||
           !json_number(v,"contractSize",&i->contract_size)||i->contract_size!=1||
           !json_number(v,"contractValueTradePrecision",&precision)||precision<0||precision>8||floor(precision)!=precision)break;
        i->qty_step=pow(10,-precision);rc=0;break;
    }
done: if(root)json_object_put(root);return rc;
}
static uint64_t iso_ms(const char *s) {
    struct tm tm={0};char *tail=strptime(s,"%Y-%m-%dT%H:%M:%S",&tm);if(!tail)return 0;
    int ms=0;if(*tail=='.') {tail++;int mult=100;while(*tail>='0'&&*tail<='9') {if(mult)ms+=(*tail-'0')*mult;mult/=10;tail++;}}
    if(strcmp(tail,"Z"))return 0;
    time_t sec=timegm(&tm);return sec>0?(uint64_t)sec*1000+(uint64_t)ms:0;
}
int ticker_parse(const char *body,const char *symbol,uint64_t received_ms,Tick *t) {
    json_object *r=json_parse_strict(body),*v=NULL,*time=NULL;int rc=-1;
    memset(t,0,sizeof(*t));t->received_ms=received_ms;
    if(!r||!str_eq(r,"result","success")||!json_object_object_get_ex(r,"ticker",&v)||
       !str_eq(v,"symbol",symbol)||!str_eq(v,"tag","perpetual")||
       !json_object_object_get_ex(r,"serverTime",&time)||!json_object_is_type(time,json_type_string))goto done;
    t->time_ms=iso_ms(json_object_get_string(time));
    if(!t->time_ms||!json_number(v,"bid",&t->bid)||!json_number(v,"ask",&t->ask)||
       !json_number(v,"bidSize",&t->bid_size)||!json_number(v,"askSize",&t->ask_size)||
       !json_number(v,"markPrice",&t->mark)||!json_number(v,"relativeFundingRate",&t->funding_hourly)||
       !boolean(v,"suspended",&t->suspended)||!boolean(v,"postOnly",&t->post_only))goto done;
    rc=0;
done:if(r)json_object_put(r);return rc;
}
int market_instrument(Market *m,const char *symbol,Instrument *i,char *err,size_t cap) {
    if(http_json(m->curl,&m->body,"https://futures.kraken.com/derivatives/api/v3/instruments",NULL,NULL,10000,err,cap))return -1;
    if(instrument_parse(m->body.data,symbol,i)) {snprintf(err,cap,"unsupported, unavailable or malformed perpetual instrument");return -1;}return 0;
}
int market_tick(Market *m,const char *symbol,Tick *t,char *err,size_t cap) {
    char url[256];snprintf(url,sizeof(url),"https://futures.kraken.com/derivatives/api/v3/tickers/%s",symbol);
    uint64_t start=monotonic_ns();int rc=http_json(m->curl,&m->body,url,NULL,NULL,3000,err,cap);m->request_ns=monotonic_ns()-start;
    if(rc)return -1;
    if(ticker_parse(m->body.data,symbol,realtime_ms(),t)) {snprintf(err,cap,"malformed perpetual ticker");return -1;}
    return 0;
}
