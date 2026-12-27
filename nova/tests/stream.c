#include "nova.h"
#include <assert.h>
#include <libwebsockets.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Run the actual service loop and callbacks with a virtual clock and sockets.
   No network, broker credentials or database are used. */
static NEngine *engine;
static lws_callback_function *dispatch;
static uint64_t seconds;
static unsigned attempts,closed;
static unsigned contexts;
static bool outage;
static int sockets[8];
static struct lws *current;
static void *opaque;
static int alpaca_sockets[3];
static void *alpaca_data[3];
static unsigned alpaca_attempts[3];
static struct lws *alpaca_socket(int ch){return (struct lws *)&alpaca_sockets[ch];}
uint64_t __wrap_n_wall(void){return 1798388761000ULL+seconds*1000;}
uint64_t __wrap_n_mono(void){return seconds*1000000000ULL;}
struct lws_context *__real_lws_create_context(const struct lws_context_creation_info *);
struct lws_context *__wrap_lws_create_context(const struct lws_context_creation_info *info) {
  contexts++;
  if(outage) {
    assert(contexts<=3);
    if(contexts==2)assert(seconds==210); /* wait for close */
    if(contexts==3)assert(seconds==570); /* doubled interval */
  }
  dispatch=info->protocols[0].callback;
  return __real_lws_create_context(info);
}
void *__wrap_lws_get_opaque_user_data(const struct lws *wsi){
  for(int ch=1;ch<=2;ch++)if(wsi==alpaca_socket(ch))return alpaca_data[ch];
  return wsi?opaque:NULL;
}
int __wrap_lws_callback_on_writable(struct lws *wsi){assert(wsi);return 1;}
int __wrap_lws_is_final_fragment(struct lws *wsi){assert(wsi);return 1;}
size_t __wrap_lws_remaining_packet_payload(struct lws *wsi){assert(wsi);return 0;}
static void event(enum lws_callback_reasons reason,char *data) {
  assert(!dispatch(current,reason,NULL,data,data?strlen(data):0));
}
static struct lws *alpaca_connect(const struct lws_client_connect_info *cc) {
  int ch=!strcmp(cc->path,"/v2/iex")?UNDERLYING:OPTION;
  assert(ch==UNDERLYING||!strcmp(cc->path,"/v1beta1/indicative"));
  assert(!*cc->pwsi&&!engine->stream_up[ch]);
  struct lws *wsi=*cc->pwsi=alpaca_socket(ch);
  alpaca_data[ch]=cc->opaque_user_data;
  unsigned attempt=++alpaca_attempts[ch];
  if(attempt==1&&ch==UNDERLYING)return wsi; /* stalled handshake */
  assert(!dispatch(wsi,LWS_CALLBACK_CLIENT_ESTABLISHED,NULL,NULL,0));
  if(attempt==1)return wsi; /* stalled authentication */
  char *auth=ch==UNDERLYING?"[{\"T\":\"success\",\"msg\":\"authenticated\"}]":
    "\x91\x82\xa1T\xa7success\xa3msg\xad" "authenticated";
  assert(!dispatch(wsi,LWS_CALLBACK_CLIENT_RECEIVE,NULL,auth,strlen(auth)));
  char *ack=ch==UNDERLYING?"[{\"T\":\"subscription\"}]":"\x91\x81\xa1T\xacsubscription";
  assert(!dispatch(wsi,LWS_CALLBACK_CLIENT_RECEIVE,NULL,ack,strlen(ack)));
  assert(engine->stream_up[ch]);
  return wsi;
}
struct lws *__wrap_lws_client_connect_via_info(const struct lws_client_connect_info *cc) {
  if(!strcmp(cc->address,"stream.data.alpaca.markets"))return alpaca_connect(cc);
  assert(!strcmp(cc->address,"uws.kraken.com"));
  assert(!*cc->pwsi&&!engine->stream_up[0]);
  attempts++;
  assert(outage||attempts<8);
  opaque=cc->opaque_user_data;
  current=*cc->pwsi=(struct lws *)&sockets[attempts%8];
  if(outage) {
    event(LWS_CALLBACK_CLIENT_ESTABLISHED,NULL);
    engine->stream_up[0]=true;
    return current;
  }
  switch(attempts) {
  case 1: return NULL; /* early pointer, synchronous failure without callback */
  case 2: assert(seconds==1);return current; /* no handshake callback */
  case 3: assert(seconds==18);event(LWS_CALLBACK_WSI_DESTROY,NULL);return current;
  case 4:
    assert(seconds==22);
    event(LWS_CALLBACK_CLIENT_CONNECTION_ERROR,"test failure");
    event(LWS_CALLBACK_WSI_DESTROY,NULL);
    return NULL;
  case 5: assert(seconds==30);break; /* partial subscription with heartbeats */
  case 6: assert(seconds==61);break; /* all subscribed but no SOL ticker */
  case 7: assert(seconds==122);break;
  }
  event(LWS_CALLBACK_CLIENT_ESTABLISHED,NULL);
  if(attempts==7)assert(!dispatch((struct lws *)&sockets[6],LWS_CALLBACK_CLIENT_CLOSED,NULL,NULL,0));
  for(int i=0;i<(attempts==5?5:6);i++) {
    char reply[192];
    snprintf(reply,sizeof(reply),"{\"success\":true,\"method\":\"subscribe\",\"result\":{\"symbol\":\"%s\",\"channel\":\"%s\"}}",
             n_groups[i%3],i<3?"ticker":"trade");
    event(LWS_CALLBACK_CLIENT_RECEIVE,reply);
  }
  return current;
}
void __wrap_lws_set_timeout(struct lws *wsi,enum pending_timeout reason,int secs) {
  if(outage) {
    assert(wsi==current&&secs==LWS_TO_KILL_SYNC&&!engine->stream_up[0]);
    closed++;
    return;
  }
  for(int ch=1;ch<=2;ch++)if(wsi==alpaca_socket(ch)) {
    assert(!engine->stream_up[ch]&&secs==LWS_TO_KILL_SYNC);
    if(seconds==15)return;
    assert(engine->stream_up[CRYPTO]&&engine->stream_up[3-ch]);
    const char *message=engine->stream_status[ch];
    if(ch==UNDERLYING)assert(seconds==260&&strstr(message,"SPY stock"));
    else if(seconds==275)assert(strstr(message,"SPY put"));
    else if(seconds==355)assert(strstr(message,"QQQ call"));
    else assert(seconds==420&&strstr(message,"held SPY option"));
    return;
  }
  assert(wsi==current&&reason==PENDING_TIMEOUT_USER_OK&&secs==LWS_TO_KILL_SYNC);
  assert(!engine->stream_up[0]);
  for(int i=0;i<3;i++)assert(!engine->assets[i].valid);
  closed++;
  if(closed==1)assert(seconds==16);
  else if(closed==2)assert(seconds==45);
  else assert(closed==3&&seconds==121);
  if(closed!=1)event(LWS_CALLBACK_CLIENT_CLOSED,NULL);
}
int __wrap_lws_service(struct lws_context *context,int timeout_ms) {
  (void)context;(void)timeout_ms;
  if(outage) {
    if(engine->stream_up[0]) {
      event(LWS_CALLBACK_CLIENT_RECEIVE_PONG,NULL);
      for(int g=0;g<3;g++)n_quote(engine,g,100,101,1,1,n_wall()-(contexts<3?6000:0),n_wall());
    }
    /* Keep both Alpaca sockets healthy throughout the active session. */
    for(int ch=1;ch<=2;ch++)if(engine->stream_up[ch])
      assert(!dispatch(alpaca_socket(ch),LWS_CALLBACK_CLIENT_RECEIVE_PONG,NULL,NULL,0));
    for(int i=3;i<=8;i++)n_quote(engine,i,100,101,1,1,n_wall(),n_wall());
    seconds++;
    nr.catalog.checked_ms=n_wall();
    if(seconds==800)atomic_store(&nr.stop,true);
    return 0;
  }
  if(attempts>=5)event(LWS_CALLBACK_CLIENT_RECEIVE_PONG,NULL);
  if(engine->stream_up[0]) {
    uint64_t now=n_wall();
    for(int g=0;g<(attempts==6?2:3);g++)n_quote(engine,g,100,101,1,1,now,now);
  }
  for(int ch=1;ch<=2;ch++)if(engine->stream_up[ch])
    assert(!dispatch(alpaca_socket(ch),LWS_CALLBACK_CLIENT_RECEIVE_PONG,NULL,NULL,0));
  /* Closed until t=200. Drop one stock and then one option side at a
     time while other quotes and pongs continue on the same socket. */
  uint64_t now=n_wall();
  if(seconds>=200&&seconds<445) {
    if(engine->stream_up[UNDERLYING]) {
      if(seconds>260)n_quote(engine,3,100,101,1,1,now,now);
      n_quote(engine,4,100,101,1,1,now,now);
    }
    if(engine->stream_up[OPTION])for(int i=5;i<=8;i++) {
      if(i==6&&seconds>215&&seconds<=275)continue;
      if(i==7&&seconds>295&&seconds<=355)continue;
      n_quote(engine,i,2,2.01,10,10,now,now);
    }
    /* A second, quiet SPY call only matters once held. */
    if(seconds==360)n_quote(engine,9,2,2.01,10,10,now,now);
    if(seconds==419)engine->positions[3]=(NPosition){.asset=9,.qty=1,.entry=2,.opened_ms=now};
    if(seconds==420)engine->positions[3]=(NPosition){.asset=-1};
  }
  seconds++;
  /* Silence with a stale clock, then silence after an early close. */
  if(seconds<445||seconds>=540)nr.catalog.checked_ms=n_wall();
  else nr.catalog.checked_ms=n_wall()-121000;
  if(seconds==620)atomic_store(&nr.stop,true);
  return 0;
}
int main(void) {
  NConfig cfg;n_defaults(&cfg);
  engine=malloc(sizeof(*engine));assert(engine);
  n_init(engine,&cfg,n_wall());
  nr.credentials=true;
  nr.catalog=(NCatalog){.count=5,.revision=1,.market_open_ms=n_wall()+200000,
    .market_close_ms=n_wall()+540000,.checked_ms=n_wall()};
  for(int k=0;k<5;k++) {
    NAsset *a=&nr.catalog.contracts[k];
    *a=(NAsset){.kind=OPTION,.group=k==2||k==3?4:3,.direction=k%2?-1:1,.strike=100+k,
      .expiry_ms=n_wall()+86400000,.eligible=true};
    snprintf(a->symbol,sizeof(a->symbol),"%s261228%c%08d",n_groups[a->group],k%2?'P':'C',100000+k*1000);
  }
  assert(!n_stream(engine,0));
  assert(attempts==7&&closed==3);
  assert(alpaca_attempts[UNDERLYING]==3&&alpaca_attempts[OPTION]==5);
  for(int g=0;g<3;g++)assert(engine->stream_up[g]&&engine->assets[g].valid);
  assert(contexts==1);
  outage=true;seconds=attempts=closed=contexts=0;
  atomic_store(&nr.stop,false);
  n_init(engine,&cfg,n_wall());
  nr.catalog.market_open_ms=nr.catalog.checked_ms=n_wall();
  nr.catalog.market_close_ms=n_wall()+210000;
  assert(!n_stream(engine,0));
  assert(contexts==3&&closed>=6&&attempts>closed);
  for(int g=0;g<3;g++)assert(engine->stream_up[g]&&engine->assets[g].valid);
  free(engine);
  puts("NOVA: Kraken and Alpaca recovery, session clock, stock, option side and held contract timeouts passed");
}
