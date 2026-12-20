#define _XOPEN_SOURCE 700
#include "perp.h"
#include <libwebsockets.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

struct Stream {
    pthread_t thread,reference_thread;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    atomic_bool stop;
    struct lws_context *context;
    struct lws *socket;
    Tick latest,reference;
    bool pending,connected,failed,reference_started;
    int subscribe;
    uint64_t messages,coalesced,last_message_ns,last_ping_ns;
    char symbol[32];
    char message[MAX_BODY+1];
    size_t used;
};
static bool str_field(json_object *o,const char *key,const char *value) {
    json_object *v=NULL;return json_object_object_get_ex(o,key,&v)&&json_object_is_type(v,json_type_string)&&!strcmp(json_object_get_string(v),value);
}
static uint64_t timestamp_ms(const char *s) {
    struct tm tm={0};char *p=strptime(s,"%Y-%m-%dT%H:%M:%S",&tm);if(!p)return 0;
    int millis=0;if(*p=='.') {p++;int mult=100;while(*p>='0'&&*p<='9') {if(mult)millis+=(*p-'0')*mult;mult/=10;p++;}}
    if(strcmp(p,"Z"))return 0;
    time_t sec=timegm(&tm);
    return sec>0?(uint64_t)sec*1000+(unsigned)millis:0;
}
int stream_parse(const char *body,const char *symbol,const Tick *reference,Tick *tick) {
    uint64_t received_ns=monotonic_ns();
    json_object *o=json_parse_strict(body),*data=NULL,*stamp=NULL,*success=NULL;int result=0;
    if(!o)return -1;
    if(json_object_object_get_ex(o,"success",&success)&&json_object_is_type(success,json_type_boolean)&&!json_object_get_boolean(success)) {result=-1;goto done;}
    if(!str_field(o,"channel","ticker"))goto done;
    if(!(str_field(o,"type","snapshot")||str_field(o,"type","update"))||
       !json_object_object_get_ex(o,"data",&data)||!json_object_is_type(data,json_type_array)||json_object_array_length(data)!=1) {result=-1;goto done;}
    json_object *v=json_object_array_get_idx(data,0);
    if(!str_field(v,"symbol",symbol))goto done;
    *tick=*reference;tick->received_ms=realtime_ms();tick->received_ns=received_ns;
    if(!json_number(v,"bid",&tick->bid)||!json_number(v,"ask",&tick->ask)||
       !json_number(v,"bid_qty",&tick->bid_size)||!json_number(v,"ask_qty",&tick->ask_size)||
       !json_object_object_get_ex(v,"timestamp",&stamp)||!json_object_is_type(stamp,json_type_string)||
       !(tick->time_ms=timestamp_ms(json_object_get_string(stamp)))) {result=-1;goto done;}
    /* Unified public ticker has no documented mark: use streamed midpoint for local valuation. */
    tick->mark=tick->bid+(tick->ask-tick->bid)*.5;
    result=1;
done:json_object_put(o);return result;
}
static void status_update(Stream *s,const char *body) {
    json_object *o=json_parse_strict(body),*data=NULL,*pairs=NULL;if(!o)return;
    if(str_field(o,"channel","instrument")&&json_object_object_get_ex(o,"data",&data)&&json_object_object_get_ex(data,"pairs",&pairs)&&json_object_is_type(pairs,json_type_array)) {
        for(size_t n=0;n<json_object_array_length(pairs);n++) {
            json_object *p=json_object_array_get_idx(pairs,n),*status=NULL;
            if(str_field(p,"symbol",s->symbol)&&json_object_object_get_ex(p,"status",&status)&&json_object_is_type(status,json_type_string)) {
                pthread_mutex_lock(&s->mutex);
                s->reference.suspended=strcmp(json_object_get_string(status),"online")!=0;
                pthread_mutex_unlock(&s->mutex);
            }
        }
    }
    json_object_put(o);
}
static int callback(struct lws *socket,enum lws_callback_reasons reason,void *user,void *in,size_t len) {
    (void)user;Stream *s=lws_context_user(lws_get_context(socket));if(!s)return 0;
    switch(reason) {
    case LWS_CALLBACK_CLIENT_ESTABLISHED:
        s->connected=true;s->failed=false;s->subscribe=0;s->used=0;s->last_message_ns=s->last_ping_ns=monotonic_ns();
        fprintf(stderr,"WebSocket connected: wss://uws.kraken.com/v2/public derivatives %s\n",s->symbol);
        lws_callback_on_writable(socket);break;
    case LWS_CALLBACK_CLIENT_WRITEABLE: {
        unsigned char buffer[LWS_PRE+512];char *p=(char *)buffer+LWS_PRE;int n;
        if(s->subscribe==0) n=snprintf(p,512,"{\"method\":\"subscribe\",\"params\":{\"channel\":\"instrument\",\"asset_class\":\"derivatives\",\"snapshot\":true},\"req_id\":1}");
        else if(s->subscribe==1) n=snprintf(p,512,"{\"method\":\"subscribe\",\"params\":{\"channel\":\"ticker\",\"asset_class\":\"derivatives\",\"symbol\":[\"%s\"],\"snapshot\":true},\"req_id\":2}",s->symbol);
        else n=snprintf(p,512,"{\"method\":\"ping\",\"req_id\":3}");
        if(lws_write(socket,buffer+LWS_PRE,(size_t)n,LWS_WRITE_TEXT)!=n)return -1;
        s->last_ping_ns=monotonic_ns();if(s->subscribe<2) {s->subscribe++;if(s->subscribe<2)lws_callback_on_writable(socket);}break;
    }
    case LWS_CALLBACK_CLIENT_RECEIVE: {
        s->last_message_ns=monotonic_ns();
        if(lws_frame_is_binary(socket)||len>MAX_BODY-s->used)return -1;
        memcpy(s->message+s->used,in,len);s->used+=len;s->message[s->used]=0;
        if(!lws_is_final_fragment(socket)||lws_remaining_packet_payload(socket))break;
        Tick reference,tick;pthread_mutex_lock(&s->mutex);reference=s->reference;pthread_mutex_unlock(&s->mutex);
        int parsed=stream_parse(s->message,s->symbol,&reference,&tick);
        if(parsed<0) {fprintf(stderr,"WebSocket invalid data or subscription rejection: %.256s\n",s->message);return -1;}
        if(parsed==1) {
            pthread_mutex_lock(&s->mutex);s->messages++;if(s->pending)s->coalesced++;s->latest=tick;s->pending=true;pthread_cond_signal(&s->cond);pthread_mutex_unlock(&s->mutex);
        } else status_update(s,s->message);
        s->used=0;break;
    }
    case LWS_CALLBACK_CLIENT_CONNECTION_ERROR:
        fprintf(stderr,"WebSocket connection error: %.128s\n",in?(const char *)in:"unknown");
        s->failed=true;s->connected=false;s->socket=NULL;break;
    case LWS_CALLBACK_CLIENT_CLOSED:
        s->failed=true;s->connected=false;s->socket=NULL;break;
    default:break;
    }
    return 0;
}
static const struct lws_protocols protocols[]={
    {.name="perplab-public",.callback=callback,.per_session_data_size=0,.rx_buffer_size=65536},
    {.name=NULL,.callback=NULL,.per_session_data_size=0,.rx_buffer_size=0}
};
static void *network_thread(void *arg) {
    Stream *s=arg;unsigned backoff=1;
    while(!atomic_load(&s->stop)) {
        struct lws_context_creation_info info;memset(&info,0,sizeof(info));
        info.port=CONTEXT_PORT_NO_LISTEN;info.protocols=protocols;info.user=s;info.options=LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT;
        info.client_ssl_ca_filepath="/etc/ssl/certs/ca-certificates.crt";
        s->context=lws_create_context(&info);if(!s->context)break;
        struct lws_client_connect_info cc;memset(&cc,0,sizeof(cc));
        cc.context=s->context;cc.address="uws.kraken.com";cc.port=443;cc.path="/v2/public";cc.host=cc.address;cc.origin=cc.address;
        cc.ssl_connection=LCCSCF_USE_SSL;cc.local_protocol_name=protocols[0].name;cc.pwsi=&s->socket;
        s->failed=false;s->connected=false;s->last_message_ns=monotonic_ns();
        if(!lws_client_connect_via_info(&cc))s->failed=true;
        while(!atomic_load(&s->stop)&&!s->failed) {
            if(lws_service(s->context,100)<0)break;
            uint64_t now=monotonic_ns();
            if(now-s->last_message_ns>UINT64_C(30000000000)) {fprintf(stderr,"WebSocket heartbeat timeout; reconnecting\n");break;}
            if(s->connected&&now-s->last_ping_ns>UINT64_C(15000000000))lws_callback_on_writable(s->socket);
        }
        bool was_connected=s->connected;lws_context_destroy(s->context);s->context=NULL;s->socket=NULL;
        pthread_mutex_lock(&s->mutex);s->pending=false;pthread_mutex_unlock(&s->mutex);
        if(was_connected)backoff=1;else if(backoff<16)backoff*=2;
        for(unsigned n=0;n<backoff*10&&!atomic_load(&s->stop);n++)sleep_ms(100);
    }
    return NULL;
}
static void *reference_thread(void *arg) {
    Stream *s=arg;Market m;if(market_init(&m))return NULL;unsigned elapsed=0;
    while(!atomic_load(&s->stop)) {
        sleep_ms(100);if(++elapsed<600)continue;elapsed=0;
        Tick t;char error[128];
        if(!market_tick(&m,s->symbol,&t,error,sizeof(error))) {
            /* Reference funding refresh only; quotes NEVER enter the trading mailbox. */
            pthread_mutex_lock(&s->mutex);s->reference.funding_hourly=t.funding_hourly;pthread_mutex_unlock(&s->mutex);
        } else fprintf(stderr,"Funding reference unavailable; retaining last observed hourly rate\n");
    }
    market_destroy(&m);return NULL;
}
Stream *stream_start(const char *symbol,const Tick *reference) {
    Stream *s=calloc(1,sizeof(*s));if(!s)return NULL;
    snprintf(s->symbol,sizeof(s->symbol),"%s",symbol);s->reference=*reference;atomic_init(&s->stop,false);
    pthread_mutex_init(&s->mutex,NULL);pthread_cond_init(&s->cond,NULL);lws_set_log_level(LLL_ERR|LLL_WARN,NULL);
    if(pthread_create(&s->thread,NULL,network_thread,s)) {pthread_mutex_destroy(&s->mutex);pthread_cond_destroy(&s->cond);free(s);return NULL;}
    if(!pthread_create(&s->reference_thread,NULL,reference_thread,s))s->reference_started=true;
    return s;
}
int stream_next(Stream *s,Tick *t) {
    pthread_mutex_lock(&s->mutex);
    if(!s->pending) {struct timespec until;clock_gettime(CLOCK_REALTIME,&until);until.tv_sec++;pthread_cond_timedwait(&s->cond,&s->mutex,&until);}
    int result=0;if(s->pending) {*t=s->latest;s->pending=false;result=1;}
    pthread_mutex_unlock(&s->mutex);return result;
}
void stream_stop(Stream *s) {
    if(!s)return;
    atomic_store(&s->stop,true);pthread_join(s->thread,NULL);if(s->reference_started)pthread_join(s->reference_thread,NULL);
    fprintf(stderr,"WebSocket messages=%llu coalesced=%llu\n",(unsigned long long)s->messages,(unsigned long long)s->coalesced);
    pthread_cond_destroy(&s->cond);pthread_mutex_destroy(&s->mutex);free(s);
}
