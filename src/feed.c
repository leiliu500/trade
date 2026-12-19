#define _GNU_SOURCE
#include "app.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>

/* Transport assembly is bounded. json-c and TLS allocate outside engine_step(). */
static struct {
    App *app;
    struct lws *socket;
    struct lws_context *ctx;
    lws_sorted_usec_list_t wake;
    char message[262144];
    size_t used;
    int subscription, retry_seconds;
    int64_t retry_at, last_rx, connected_at;
    bool connecting;
} feed;
static json_object *get(json_object *o,const char *key) {json_object *v=NULL;json_object_object_get_ex(o,key,&v);return v;}
static const char *string(json_object *o,const char *key) {const char *s=json_object_get_string(get(o,key));return s?s:"";}
static double number(json_object *o,const char *key) {
    json_object *v=get(o,key);return v&&(json_object_is_type(v,json_type_double)||json_object_is_type(v,json_type_int))?json_object_get_double(v):NAN;
}
static int64_t timestamp(const char *s) {
    struct tm tm={0};char *tail=strptime(s,"%Y-%m-%dT%H:%M:%S",&tm);if(!tail)return 0;
    double fraction=0;
    if(*tail=='.'){char *end;fraction=strtod(tail,&end);tail=end;}
    if(strcmp(tail,"Z")||fraction<0||fraction>=1)return 0;
    return (int64_t)timegm(&tm)*1000+(int64_t)(fraction*1000);
}
bool feed_message(App *a,const char *data,size_t len) {
    if(len>262143)return false;
    json_tokener *tok=json_tokener_new();
    json_object *root=json_tokener_parse_ex(tok,data,(int)len);
    bool parsed=json_tokener_get_error(tok)==json_tokener_success;
    json_tokener_free(tok);if(!parsed||!root){if(root)json_object_put(root);return false;}
    Engine *e=&a->engine;int64_t now=wall_ms();e->now=now;
    const char *channel=string(root,"channel");json_object *rows=get(root,"data");
    bool ok=true;
    if(!strcmp(string(root,"method"),"subscribe")) {
        if(!json_object_get_boolean(get(root,"success"))){engine_event(e,"feed_error",string(root,"error"));ok=false;}
        else engine_event(e,"subscription","Kraken subscription accepted");
    } else if(!strcmp(channel,"status") && json_object_is_type(rows,json_type_array) && json_object_array_length(rows)) {
        const char *status=string(json_object_array_get_idx(rows,0),"system");
        bool online=!strcmp(status,"online");
        if(e->exchange_online!=online)engine_event(e,"exchange_status",status);
        e->exchange_online=online;
    } else if(!strcmp(channel,"ticker") && json_object_is_type(rows,json_type_array)) {
        for(size_t n=0;n<json_object_array_length(rows);n++) {
            json_object *v=json_object_array_get_idx(rows,n);int i=market_index(string(v,"symbol"));
            int64_t ts=timestamp(string(v,"timestamp"));
            if(ts>now+2000 || ts<now-e->config.stale_ms)continue;
            /* Future exchange timestamps within clock tolerance use local arrival time. */
            Quote q={number(v,"bid"),number(v,"ask"),number(v,"bid_qty"),number(v,"ask_qty"),ts>now?now:ts};
            engine_quote(e,i,q);
        }
    } else if(!strcmp(channel,"trade") && !strcmp(string(root,"type"),"update") && json_object_is_type(rows,json_type_array)) {
        for(size_t n=0;n<json_object_array_length(rows);n++) {
            json_object *v=json_object_array_get_idx(rows,n);int i=market_index(string(v,"symbol"));if(i<0)continue;
            int64_t id=json_object_get_int64(get(v,"trade_id")),ts=timestamp(string(v,"timestamp"));
            const char *side=string(v,"side");double qty=number(v,"qty");
            if(id<=e->markets[i].last_trade_id || ts<now-e->config.stale_ms||ts>now+2000||!isfinite(qty)||qty<=0)continue;
            if(strcmp(side,"buy")&&strcmp(side,"sell"))continue;
            e->markets[i].last_trade_id=id;engine_trade_at(e,i,qty,!strcmp(side,"buy"),now);
        }
    }
    json_object_put(root);return ok;
}
static void disconnected(const char *reason) {
    engine_disconnect(&feed.app->engine);feed.socket=NULL;feed.connecting=false;feed.used=0;
    engine_event(&feed.app->engine,"disconnected",reason);
    int delay=feed.retry_seconds?feed.retry_seconds:1;
    feed.retry_at=wall_ms()+delay*1000+(rand()%500);
    feed.retry_seconds=delay<32?delay*2:60;
}
static int callback(struct lws *wsi,enum lws_callback_reasons reason,void *user,void *in,size_t len) {
    (void)user;
    switch(reason) {
    case LWS_CALLBACK_CLIENT_ESTABLISHED:
        feed.socket=wsi;feed.connecting=false;feed.app->engine.connected=true;
        feed.last_rx=feed.connected_at=wall_ms();feed.subscription=0;
        engine_event(&feed.app->engine,"connected","Kraken public WebSocket v2 connected");
        lws_callback_on_writable(wsi);break;
    case LWS_CALLBACK_CLIENT_WRITEABLE: {
        const char *s=feed.subscription==0?
            "{\"method\":\"subscribe\",\"params\":{\"channel\":\"ticker\",\"symbol\":[\"BTC/USD\",\"ETH/USD\"],\"event_trigger\":\"bbo\",\"snapshot\":true}}":
            "{\"method\":\"subscribe\",\"params\":{\"channel\":\"trade\",\"symbol\":[\"BTC/USD\",\"ETH/USD\"],\"snapshot\":false}}";
        if(feed.subscription>=2)break;
        unsigned char buf[LWS_PRE+512];size_t n=strlen(s);memcpy(buf+LWS_PRE,s,n);
        if(lws_write(wsi,buf+LWS_PRE,n,LWS_WRITE_TEXT)!=(int)n)return -1;
        if(++feed.subscription<2)lws_callback_on_writable(wsi);
        break;
    }
    case LWS_CALLBACK_CLIENT_RECEIVE:
        feed.last_rx=wall_ms();
        if(len>sizeof(feed.message)-1-feed.used)return -1;
        memcpy(feed.message+feed.used,in,len);feed.used+=len;
        if(lws_is_final_fragment(wsi)&&!lws_remaining_packet_payload(wsi)) {
            feed.message[feed.used]=0;
            bool ok=feed_message(feed.app,feed.message,feed.used);feed.used=0;if(!ok)return -1;
        }
        break;
    case LWS_CALLBACK_CLIENT_CONNECTION_ERROR:disconnected("Connection failed; backing off before reconnect");break;
    case LWS_CALLBACK_CLIENT_CLOSED:disconnected("Connection closed; pending orders cancelled");break;
    default:break;
    }
    return 0;
}
static const struct lws_protocols protocols[]={
    {.name="kraken",.callback=callback,.per_session_data_size=0,.rx_buffer_size=65536},
    {0}
};
static void wake(lws_sorted_usec_list_t *sul) {
    (void)sul;
    int ms=feed.app->engine.config.decision_ms;
    if(ms>50)ms=50;
    lws_sul_schedule(feed.ctx,0,&feed.wake,wake,(lws_usec_t)ms*1000);
}
struct lws_context *feed_start(App *a) {
    memset(&feed,0,sizeof(feed));feed.app=a;
    struct lws_context_creation_info info={0};info.port=CONTEXT_PORT_NO_LISTEN;info.protocols=protocols;
    info.options=LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT;info.fd_limit_per_thread=16;
    lws_set_log_level(LLL_ERR|LLL_WARN,NULL);
    feed.ctx=lws_create_context(&info);
    if(feed.ctx)lws_sul_schedule(feed.ctx,0,&feed.wake,wake,1000);
    return feed.ctx;
}
void feed_poll(struct lws_context *ctx,App *a) {
    (void)a;int64_t now=wall_ms();
    if(!feed.socket&&!feed.connecting&&now>=feed.retry_at) {
        struct lws_client_connect_info c={0};c.context=ctx;c.address="ws.kraken.com";c.port=443;c.path="/v2";
        c.host=c.address;c.origin=c.address;c.ssl_connection=LCCSCF_USE_SSL;c.protocol=protocols[0].name;
        feed.connecting=true;
        if(!lws_client_connect_via_info(&c)&&feed.connecting)disconnected("Unable to start connection");
    }
    if(feed.socket&&now-feed.last_rx>15000)lws_set_timeout(feed.socket,PENDING_TIMEOUT_USER_OK,LWS_TO_KILL_ASYNC);
    if(feed.socket&&now-feed.connected_at>30000)feed.retry_seconds=1;
    lws_service(ctx,0);
}
void demo_tick(Engine *e,int64_t now,int step) {
    e->connected=e->exchange_online=true;
    /* Deliberately exaggerated deterministic prices exercise fills, losses and exits. */
    for(int i=0;i<ASSETS;i++) {
        double phase=(step%180),trend=phase<90?phase:180-phase;
        double mid=(i?3000:90000)*exp(0.0014*trend+0.0001*sin(step*0.31+i));
        Quote q={mid*(1-0.00002),mid*(1+0.00002),phase<90?20:5,phase<90?5:20,now};
        engine_quote(e,i,q);engine_trade(e,i,2,phase<90);
    }
}
