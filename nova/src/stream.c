#include "nova.h"
#include <libwebsockets.h>
#include <msgpack.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct {
  NEngine *engine;
  struct lws *wsi;
  int channel,stage;
  bool connecting;
  size_t used;
  unsigned backoff,subscription_mask;
  uint64_t retry_ms,phase_ms,last_rx,last_ping;
  char frame[1024*1024];
} Stream;
static Stream feeds[3];
static struct lws_context *context;
static lws_sorted_usec_list_t timer;
static uint64_t monotonic_ms(void){return n_mono()/1000000;}
static void retry(Stream *s,const char *reason) {
  NEngine *e=s->engine;
  int ch=s->channel;
  s->wsi=NULL;s->connecting=false;s->stage=0;s->used=0;
  n_disconnect(e,ch);
  if(reason)snprintf(e->stream_status[ch],128,"%s %.84s; retrying in %us",
                     ch==0?"Kraken":"Alpaca",reason,s->backoff);
  fprintf(stderr,"NOVA %s: %s\n",ch==CRYPTO?"crypto":ch==UNDERLYING?"stock":"options",e->stream_status[ch]);
  s->retry_ms=monotonic_ms()+(uint64_t)s->backoff*1000;
  s->backoff=s->backoff<30?s->backoff*2:60;
}
static bool quote_recent(const NAsset *a,uint64_t wall) {
  return a->valid&&wall>=a->recv_ms&&wall-a->recv_ms<60000;
}
static const char *alpaca_quote_timeout(const NEngine *e,int channel,uint64_t wall) {
  if(!n_options_open(e,wall)||wall-e->market_open_ms<60000)return NULL;
  for(int g=3;g<N_GROUPS;g++) {
    if(channel==UNDERLYING) {
      if(!quote_recent(&e->assets[g],wall))return g==3?"SPY stock quote timeout":"QQQ stock quote timeout";
      continue;
    }
    /* A quiet strike is normal. Check each subscribed side as a group,
       plus the specific contract needed to manage a held position. */
    bool calls=false,puts=false,call_recent=false,put_recent=false;
    for(int i=5;i<N_ASSETS;i++) {
      const NAsset *a=&e->assets[i];
      if(a->group!=g||!a->eligible)continue;
      if(a->direction>0){calls=true;call_recent|=quote_recent(a,wall);}
      else {puts=true;put_recent|=quote_recent(a,wall);}
    }
    if(calls&&!call_recent)return g==3?"SPY call quote timeout":"QQQ call quote timeout";
    if(puts&&!put_recent)return g==3?"SPY put quote timeout":"QQQ put quote timeout";
    const NPosition *p=&e->positions[g];
    if(p->qty>0&&p->asset>=5&&p->asset<N_ASSETS&&!quote_recent(&e->assets[p->asset],wall))
      return g==3?"held SPY option quote timeout":"held QQQ option quote timeout";
  }
  return NULL;
}
static const char *timeout_reason(const Stream *s,uint64_t now) {
  if(s->connecting)return now-s->phase_ms>=15000?"connection timeout":NULL;
  if(!s->engine->stream_up[s->channel]&&now-s->phase_ms>=15000)return "subscription timeout";
  if(now-s->last_rx>=60000)return "receive timeout";
  /* Heartbeats and trades can continue after the ticker stops. Allow a
     full grace period for the new socket, regardless of the previous quote. */
  if(now-s->phase_ms>=60000) {
    uint64_t wall=n_wall();
    if(s->channel!=CRYPTO)return alpaca_quote_timeout(s->engine,s->channel,wall);
    for(int g=0;g<3;g++)if(!quote_recent(&s->engine->assets[g],wall))return "ticker timeout";
  }
  return NULL;
}
static void wake(lws_sorted_usec_list_t *t){lws_sul_schedule(context,0,t,wake,100*LWS_US_PER_MS);}
static void pack_string(msgpack_packer *p,const char *s){msgpack_pack_str(p,strlen(s));msgpack_pack_str_body(p,s,strlen(s));}
static void pack_json(msgpack_packer *p,json_object *o) {
  if(json_object_is_type(o,json_type_object)) {
    msgpack_pack_map(p,json_object_object_length(o));
    json_object_object_foreach(o,key,val){pack_string(p,key);pack_json(p,val);}
  } else if(json_object_is_type(o,json_type_array)) {
    size_t n=json_object_array_length(o);msgpack_pack_array(p,n);
    for(size_t i=0;i<n;i++)pack_json(p,json_object_array_get_idx(o,i));
  } else pack_string(p,json_object_get_string(o));
}
static int send_object(struct lws *wsi,json_object *o,bool packed) {
  unsigned char buf[LWS_PRE+8192];size_t size;const char *data;msgpack_sbuffer sb;
  msgpack_sbuffer_init(&sb);
  if(packed){msgpack_packer p;msgpack_packer_init(&p,&sb,msgpack_sbuffer_write);pack_json(&p,o);data=sb.data;size=sb.size;}
  else {data=json_object_to_json_string_ext(o,JSON_C_TO_STRING_PLAIN);size=strlen(data);}
  int result=-1;
  if(size<=8192){memcpy(buf+LWS_PRE,data,size);result=lws_write(wsi,buf+LWS_PRE,size,packed?LWS_WRITE_BINARY:LWS_WRITE_TEXT)==(int)size?0:-1;}
  memset(buf,0,sizeof(buf));msgpack_sbuffer_destroy(&sb);return result;
}
static int callback(struct lws *wsi,enum lws_callback_reasons reason,void *user,void *in,size_t len) {
  (void)user;Stream *s=lws_get_opaque_user_data(wsi);if(!s||s->wsi!=wsi)return 0;
  NEngine *e=s->engine;
  switch(reason) {
  case LWS_CALLBACK_CLIENT_APPEND_HANDSHAKE_HEADER:
    if(s->channel==2) {
      unsigned char **p=in,*end=*p+len;
      if(lws_add_http_header_by_name(wsi,(const unsigned char *)"content-type:",
        (const unsigned char *)"application/msgpack",19,p,end))return -1;
    }
    break;
  case LWS_CALLBACK_CLIENT_ESTABLISHED:
    s->connecting=false;s->stage=1;s->used=0;s->subscription_mask=0;
    s->phase_ms=s->last_rx=s->last_ping=monotonic_ms();
    snprintf(e->stream_status[s->channel],128,"%s",s->channel?"Connected; authenticating Alpaca":"Connected; subscribing Kraken derivatives");
    lws_callback_on_writable(wsi);break;
  case LWS_CALLBACK_CLIENT_WRITEABLE: {
    if(s->channel==0) {
      json_object *o=json_object_new_object();
      json_object_object_add(o,"method",json_object_new_string(s->stage<3?"subscribe":"ping"));
      if(s->stage<3) {
        json_object *params=json_object_new_object(),*symbols=json_object_new_array();
        json_object_object_add(params,"channel",json_object_new_string(s->stage==1?"ticker":"trade"));
        json_object_object_add(params,"asset_class",json_object_new_string("derivatives"));
        for(int g=0;g<3;g++)json_object_array_add(symbols,json_object_new_string(n_groups[g]));
        json_object_object_add(params,"symbol",symbols);
        json_object_object_add(params,"snapshot",json_object_new_boolean(s->stage==1));
        json_object_object_add(o,"params",params);s->stage++;
      }
      int rc=send_object(wsi,o,false);json_object_put(o);s->last_ping=monotonic_ms();
      if(rc)return -1;
      if(s->stage<3)lws_callback_on_writable(wsi);
      break;
    }
    if(s->stage==3) {
      unsigned char ping[LWS_PRE+1]={0};s->last_ping=monotonic_ms();
      if(lws_write(wsi,ping+LWS_PRE,0,LWS_WRITE_PING)<0)return -1;
      break;
    }
    if(s->stage!=1&&s->stage!=2)break;
    json_object *o=json_object_new_object();
    json_object_object_add(o,"action",json_object_new_string(s->stage==1?"auth":"subscribe"));
    if(s->stage==1) {
      json_object_object_add(o,"key",json_object_new_string(getenv("ALPACA_API_KEY")));
      json_object_object_add(o,"secret",json_object_new_string(getenv("ALPACA_API_SECRET")));
      s->stage=0;
    } else {
      json_object *arr=json_object_new_array();
      for(int i=0;i<N_ASSETS;i++) {
        NAsset *a=&e->assets[i];bool held=false;
        for(int g=0;g<N_GROUPS;g++)if(e->positions[g].asset==i)held=true;
        if(*a->symbol&&(int)a->kind==s->channel&&(a->eligible||held))json_object_array_add(arr,json_object_new_string(a->symbol));
      }
      json_object_object_add(o,"quotes",arr);json_object_object_add(o,"trades",json_object_get(arr));s->stage=3;
    }
    int rc=send_object(wsi,o,s->channel==2);json_object_put(o);if(rc)return -1;break;
  }
  case LWS_CALLBACK_CLIENT_RECEIVE:
    if(s->used+len>sizeof(s->frame))return -1;
    memcpy(s->frame+s->used,in,len);s->used+=len;s->last_rx=monotonic_ms();
    if(lws_is_final_fragment(wsi)&&!lws_remaining_packet_payload(wsi)) {
      uint64_t recv=n_wall();
      json_object *o=n_decode(s->frame,s->used,s->channel==2);s->used=0;if(!o)return -1;
      bool fatal=false;
      if(s->channel==0) {
        json_object *success=n_member(o,"success");
        if(success&&!json_object_get_boolean(success)) {
          snprintf(e->stream_status[0],128,"Kraken subscription error: %.88s",n_string(o,"error"));fatal=true;
        } else if(!strcmp(n_string(o,"method"),"subscribe")&&success) {
          json_object *result=n_member(o,"result");int g=n_find(e,n_string(result,"symbol"));
          const char *channel=n_string(result,"channel");
          if(g>=0&&g<3&&(!strcmp(channel,"ticker")||!strcmp(channel,"trade")))
            s->subscription_mask|=1u<<(g+(!strcmp(channel,"trade")?3:0));
          if(s->subscription_mask==63) {
            e->stream_up[0]=true;s->backoff=1;
            snprintf(e->stream_status[0],128,"Kraken perpetual futures subscribed; local paper execution");
          }
        }
        if(!fatal)n_kraken_feed(e,o,recv);
        json_object_put(o);if(fatal)return -1;break;
      }
      size_t count=json_object_is_type(o,json_type_array)?json_object_array_length(o):0;
      for(size_t i=0;i<count;i++) {
        json_object *v=json_object_array_get_idx(o,i);const char *type=n_string(v,"T");
        if(!strcmp(type,"success")&&!strcmp(n_string(v,"msg"),"authenticated")) {
          s->stage=2;s->backoff=1;lws_callback_on_writable(wsi);
        } else if(!strcmp(type,"subscription")) {
          e->stream_up[s->channel]=true;
          snprintf(e->stream_status[s->channel],128,"%s subscribed; local paper execution",s->channel==1?"IEX stock":"Indicative options (modified quotes)");
        } else if(!strcmp(type,"error")) {
          int code=(int)n_number(v,"code");
          snprintf(e->stream_status[s->channel],128,"Alpaca stream error %d; check entitlement/connection limits",code);
          s->backoff=60;fatal=true;
        }
      }
      if(!fatal)n_feed(e,o,recv);
      json_object_put(o);if(fatal)return -1;
    }
    break;
  case LWS_CALLBACK_CLIENT_RECEIVE_PONG:s->last_rx=monotonic_ms();break;
  case LWS_CALLBACK_CLIENT_CONNECTION_ERROR:
    retry(s,s->channel==0&&in?(const char *)in:"connection error");
    break;
  case LWS_CALLBACK_CLIENT_CLOSED:
  case LWS_CALLBACK_WSI_DESTROY:
    retry(s,!strncmp(e->stream_status[s->channel],"Alpaca stream error",19)||
            !strncmp(e->stream_status[s->channel],"Kraken subscription error",25)?NULL:"disconnected");
    break;
  default:break;
  }
  return 0;
}
/* The shared context also owns the Alpaca sockets. Keep those intact if
   the session may be active or an option still needs management. */
static bool can_rebuild(const NEngine *e,uint64_t wall) {
  for(int g=3;g<N_GROUPS;g++)if(e->positions[g].asset>=0)return false;
  if(!nr.credentials)return true;
  if(!n_calendar_fresh(e,wall)||!e->market_open_ms)return false;
  return e->market_open_ms>wall+60000||(e->market_close_ms&&wall>=e->market_close_ms);
}
static void close_context(NEngine *e) {
  lws_sul_cancel(&timer);
  for(int ch=0;ch<3;ch++) {
    feeds[ch].wsi=NULL;
    n_disconnect(e,ch);
  }
  lws_context_destroy(context);context=NULL;
}
int n_stream(NEngine *e,unsigned seconds) {
  struct lws_protocols protocols[]={{"nova",callback,0,65536,0,NULL,0},{NULL,NULL,0,0,0,NULL,0}};
  struct lws_context_creation_info ci={0};ci.port=CONTEXT_PORT_NO_LISTEN;ci.protocols=protocols;ci.options=LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT;
  lws_set_log_level(LLL_ERR|LLL_WARN,NULL);
  uint64_t started=n_wall(),published=0,revision=0;
  uint64_t last_book=monotonic_ms(),last_recv=0,rebuild_delay=180000;
  int result=0;
  while(!atomic_load(&nr.stop)&&(!seconds||n_wall()-started<(uint64_t)seconds*1000)) {
    uint64_t now=n_wall();NCatalog catalog;
    pthread_mutex_lock(&nr.mu);catalog=nr.catalog;pthread_mutex_unlock(&nr.mu);
    e->market_open_ms=catalog.market_open_ms;e->market_close_ms=catalog.market_close_ms;e->calendar_checked_ms=catalog.checked_ms;
    /* Unlike socket timers this deadline survives reconnection attempts,
       subscription replies, heartbeats and rejected quotes. */
    uint64_t ms=monotonic_ms();
    if(context&&ms-last_book>=rebuild_delay&&can_rebuild(e,now)) {
      fprintf(stderr,"NOVA no accepted Kraken quotes for %llus. Rebuilding WebSocket context\n",
              (unsigned long long)((ms-last_book)/1000));
      close_context(e);
      last_book=ms;
      rebuild_delay=rebuild_delay<900000?rebuild_delay*2:1800000;
    }
    if(!context) {
      context=lws_create_context(&ci);
      if(!context){result=1;break;}
      for(int ch=0;ch<3;ch++)feeds[ch]=(Stream){.engine=e,.channel=ch,.backoff=1};
      lws_sul_schedule(context,0,&timer,wake,100*LWS_US_PER_MS);
    }
    if(catalog.revision!=revision) {
      char before[N_ASSETS][32];for(int i=0;i<N_ASSETS;i++)snprintf(before[i],32,"%s",e->assets[i].symbol);
      for(int i=5;i<N_ASSETS;i++)e->assets[i].eligible=false;
      for(unsigned i=0;i<catalog.count;i++)n_contract(e,&catalog.contracts[i]);
      bool changed=false;
      for(int i=5;i<N_ASSETS;i++)if(strcmp(before[i],e->assets[i].symbol))changed=true;
      if(changed&&feeds[2].wsi)lws_set_timeout(feeds[2].wsi,PENDING_TIMEOUT_USER_OK,LWS_TO_KILL_ASYNC);
      revision=catalog.revision;
    }
    for(int ch=0;ch<3;ch++) {
      Stream *s=&feeds[ch];
      if(ch!=0&&!nr.credentials)continue; /* Kraken public futures needs no Alpaca key. */
      if(ch==2&&!catalog.count) {snprintf(e->stream_status[ch],128,"Waiting for SPY/QQQ contract discovery");continue;}
      if(!s->wsi&&monotonic_ms()>=s->retry_ms) {
        struct lws_client_connect_info cc={0};cc.context=context;cc.address=ch==0?"uws.kraken.com":"stream.data.alpaca.markets";
        cc.host=cc.address;cc.origin=cc.address;cc.port=443;cc.ssl_connection=LCCSCF_USE_SSL;
        cc.path=ch==0?"/v2/public":ch==1?"/v2/iex":"/v1beta1/indicative";
        cc.local_protocol_name="nova";cc.opaque_user_data=s;cc.pwsi=&s->wsi;s->connecting=true;
        s->phase_ms=monotonic_ms();
        /* A synchronous failure may already have run the error callback.
           A NULL return never leaves us owning a usable connection. */
        if(!lws_client_connect_via_info(&cc)&&s->connecting)retry(s,"connect failed");
      }
      if(s->wsi) {
        uint64_t ms=monotonic_ms();
        const char *reason=timeout_reason(s,ms);
        if(reason) {
          /* Outside lws_service: detach before closing so a close callback
             can't schedule a second retry, even if no callback arrives. */
          struct lws *expired=s->wsi;
          retry(s,reason);
          lws_set_timeout(expired,PENDING_TIMEOUT_USER_OK,LWS_TO_KILL_SYNC);
        } else if(s->stage==3&&ms-s->last_ping>20000)lws_callback_on_writable(s->wsi);
      }
    }
    if(lws_service(context,0)<0) {
      fprintf(stderr,"NOVA WebSocket service failed. Stopping for supervisor restart\n");
      result=1;break;
    }
    n_tick(e,n_wall());e->storage_ok=!atomic_load(&nr.storage_failed);
    for(int g=0;g<3;g++) {
      const NAsset *a=&e->assets[g];
      if(a->valid&&a->recv_ms>last_recv) {
        last_recv=a->recv_ms;
        last_book=monotonic_ms();rebuild_delay=180000;
      }
    }
    if(now-published>=250){n_publish(e);published=now;}
  }
  if(context){lws_sul_cancel(&timer);lws_context_destroy(context);context=NULL;}
  n_publish(e);return result;
}
