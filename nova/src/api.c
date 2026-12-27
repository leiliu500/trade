#include "nova.h"
#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
typedef struct {char *data;size_t size;} Buffer;
static size_t receive(void *p,size_t size,size_t n,void *arg) {
  Buffer *b=arg;if(size && n>SIZE_MAX/size)return 0;size_t bytes=size*n;
  if(bytes>8*1024*1024-b->size)return 0;
  char *next=realloc(b->data,b->size+bytes+1);if(!next)return 0;
  b->data=next;memcpy(b->data+b->size,p,bytes);b->size+=bytes;b->data[b->size]=0;return bytes;
}
static bool safe(const char *s){return s&&*s&&strlen(s)<500&&!strpbrk(s,"\r\n");}
static json_object *request(const char *url,json_object *body,long *status,uint64_t *retry_after_s) {
  bool ai=retry_after_s!=NULL;
  if(ai)*retry_after_s=0;
  *status=0;
  const char *key=getenv(ai?"OPENAI_API_KEY":"ALPACA_API_KEY"),*secret=getenv("ALPACA_API_SECRET");
  if(!safe(key)||(!ai&&!safe(secret)))return NULL;
  CURL *c=curl_easy_init();if(!c)return NULL;
  struct curl_slist *h=NULL;char header[600];Buffer b={0};
  snprintf(header,sizeof(header),ai?"Authorization: Bearer %s":"APCA-API-KEY-ID: %s",key);h=curl_slist_append(h,header);
  if(!ai){snprintf(header,sizeof(header),"APCA-API-SECRET-KEY: %s",secret);h=curl_slist_append(h,header);}
  h=curl_slist_append(h,"Content-Type: application/json");
  curl_easy_setopt(c,CURLOPT_URL,url);curl_easy_setopt(c,CURLOPT_HTTPHEADER,h);
  curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,receive);curl_easy_setopt(c,CURLOPT_WRITEDATA,&b);
  curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,10L);curl_easy_setopt(c,CURLOPT_TIMEOUT,ai?45L:15L);
  curl_easy_setopt(c,CURLOPT_NOSIGNAL,1L);curl_easy_setopt(c,CURLOPT_PROTOCOLS_STR,"https");
  if(body)curl_easy_setopt(c,CURLOPT_POSTFIELDS,json_object_to_json_string_ext(body,JSON_C_TO_STRING_PLAIN));
  CURLcode rc=curl_easy_perform(c);curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,status);
  curl_off_t delay=0;
  if(ai&&curl_easy_getinfo(c,CURLINFO_RETRY_AFTER,&delay)==CURLE_OK&&delay>0)
    *retry_after_s=delay>86400?86400:(uint64_t)delay;
  /* Keep provider error codes private to the AI worker. Alpaca callers expect
     NULL for every unsuccessful request. */
  json_object *o=rc==CURLE_OK&&(ai||*status==200)&&b.data?json_tokener_parse(b.data):NULL;
  free(b.data);curl_slist_free_all(h);curl_easy_cleanup(c);return o;
}
json_object *n_get(const char *url,long *status){return request(url,NULL,status,NULL);}
json_object *n_response(json_object *body,long *status,uint64_t *retry_after_s){
  return request("https://api.openai.com/v1/responses",body,status,retry_after_s);
}
