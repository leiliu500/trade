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
  uint64_t retry_ms,last_rx,last_ping;
  char frame[1024*1024];
} Stream;
static Stream feeds[3];
static struct lws_context *context;
static lws_sorted_usec_list_t timer;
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
  (void)user;Stream *s=lws_get_opaque_user_data(wsi);if(!s)return 0;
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
    s->connecting=false;s->stage=1;s->used=0;s->subscription_mask=0;s->last_rx=n_wall();s->last_ping=s->last_rx;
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
      int rc=send_object(wsi,o,false);json_object_put(o);s->last_ping=n_wall();
      if(rc)return -1;
      if(s->stage<3)lws_callback_on_writable(wsi);
      break;
    }
    if(s->stage==3) {
      unsigned char ping[LWS_PRE+1]={0};s->last_ping=n_wall();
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
    memcpy(s->frame+s->used,in,len);s->used+=len;s->last_rx=n_wall();
    if(lws_is_final_fragment(wsi)&&!lws_remaining_packet_payload(wsi)) {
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
        if(!fatal)n_kraken_feed(e,o,s->last_rx);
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
      if(!fatal)n_feed(e,o,s->last_rx);
      json_object_put(o);if(fatal)return -1;
    }
    break;
  case LWS_CALLBACK_CLIENT_RECEIVE_PONG:s->last_rx=n_wall();break;
  case LWS_CALLBACK_CLIENT_CONNECTION_ERROR:
  case LWS_CALLBACK_CLIENT_CLOSED:
    s->wsi=NULL;s->connecting=false;s->stage=0;s->used=0;
    n_disconnect(e,s->channel);
    if(s->channel==0&&reason==LWS_CALLBACK_CLIENT_CONNECTION_ERROR&&in)
      snprintf(e->stream_status[0],128,"Kraken connection error: %.88s",(const char *)in);
    else if(strncmp(e->stream_status[s->channel],"Alpaca stream error",19)&&strncmp(e->stream_status[s->channel],"Kraken ",7))
      snprintf(e->stream_status[s->channel],128,"Disconnected; retrying");
    else if(s->channel==0&&!strncmp(e->stream_status[0],"Kraken perpetual",16))
      snprintf(e->stream_status[0],128,"Kraken disconnected; retrying");
    s->retry_ms=n_wall()+(uint64_t)s->backoff*1000;s->backoff=s->backoff<30?s->backoff*2:60;
    break;
  default:break;
  }
  return 0;
}
int n_stream(NEngine *e,unsigned seconds) {
  struct lws_protocols protocols[]={{"nova",callback,0,65536,0,NULL,0},{NULL,NULL,0,0,0,NULL,0}};
  struct lws_context_creation_info ci={0};ci.port=CONTEXT_PORT_NO_LISTEN;ci.protocols=protocols;ci.options=LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT;
  lws_set_log_level(LLL_ERR|LLL_WARN,NULL);context=lws_create_context(&ci);if(!context)return 1;
  for(int ch=0;ch<3;ch++)feeds[ch]=(Stream){.engine=e,.channel=ch,.backoff=1};
  lws_sul_schedule(context,0,&timer,wake,100*LWS_US_PER_MS);
  uint64_t started=n_wall(),published=0,revision=0;
  while(!atomic_load(&nr.stop)&&(!seconds||n_wall()-started<(uint64_t)seconds*1000)) {
    uint64_t now=n_wall();NCatalog catalog;
    pthread_mutex_lock(&nr.mu);catalog=nr.catalog;pthread_mutex_unlock(&nr.mu);
    e->market_open_ms=catalog.market_open_ms;e->market_close_ms=catalog.market_close_ms;e->calendar_checked_ms=catalog.checked_ms;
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
      if(!s->wsi&&!s->connecting&&now>=s->retry_ms) {
        struct lws_client_connect_info cc={0};cc.context=context;cc.address=ch==0?"uws.kraken.com":"stream.data.alpaca.markets";
        cc.host=cc.address;cc.origin=cc.address;cc.port=443;cc.ssl_connection=LCCSCF_USE_SSL;
        cc.path=ch==0?"/v2/public":ch==1?"/v2/iex":"/v1beta1/indicative";
        cc.local_protocol_name="nova";cc.opaque_user_data=s;cc.pwsi=&s->wsi;s->connecting=true;
        if(!lws_client_connect_via_info(&cc)){s->connecting=false;s->retry_ms=now+5000;}
      }
      now=n_wall(); /* Connect callbacks can advance timestamps synchronously. */
      if(s->wsi&&!s->connecting) {
        if(now-s->last_rx>60000)lws_set_timeout(s->wsi,PENDING_TIMEOUT_USER_OK,LWS_TO_KILL_ASYNC);
        else if(s->stage==3&&now-s->last_ping>20000)lws_callback_on_writable(s->wsi);
        else if(s->stage!=3&&now-s->last_rx>15000)lws_set_timeout(s->wsi,PENDING_TIMEOUT_USER_OK,LWS_TO_KILL_ASYNC);
      }
    }
    lws_service(context,0);n_tick(e,n_wall());e->storage_ok=!atomic_load(&nr.storage_failed);
    if(now-published>=250){n_publish(e);published=now;}
  }
  lws_sul_cancel(&timer);lws_context_destroy(context);context=NULL;n_publish(e);return 0;
}
