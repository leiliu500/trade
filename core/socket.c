#include "desk.h"
#include <libwebsockets.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define SUB(channel,more) "{\"method\":\"subscribe\",\"params\":{\"channel\":\"" channel "\",\"asset_class\":\"derivatives\",\"symbol\":[\"PF_XBTUSD\",\"PF_ETHUSD\"]" more "}}"
static const char *const requests[]={
    SUB("book",",\"depth\":10,\"snapshot\":true"),
    SUB("ticker",",\"snapshot\":true"),
    SUB("trade",",\"snapshot\":false")
};
typedef struct {
    Desk *desk;
    struct lws *conn;
    struct lws_context *ctx;
    lws_sorted_usec_list_t timer;
    bool dialing;
    int next, delay;
    Time retry, last, opened, ping;
    size_t bytes;
    char frame[262144];
} Transport;
static volatile sig_atomic_t stopping;
static void finish(int sig){(void)sig;stopping=1;}
static void lost(Transport *t) {
    if(!t->dialing&&!t->conn) return;
    t->dialing=false; t->conn=NULL;
    t->desk->now=utc_ms();
    disconnect_feed(t->desk);
    report(t->desk,-1,"Disconnected","Reconnecting with backoff",0,0,0,0);
    t->retry=t->desk->now+t->delay;
    if(t->delay<32000) t->delay*=2;
}
static int handle(struct lws *w,enum lws_callback_reasons event,void *session,void *input,size_t size) {
    (void)session;
    switch(event){
    case LWS_CALLBACK_CLIENT_ESTABLISHED:
    case LWS_CALLBACK_CLIENT_WRITEABLE:
    case LWS_CALLBACK_CLIENT_RECEIVE:
    case LWS_CALLBACK_CLIENT_CLOSED:
    case LWS_CALLBACK_CLIENT_CONNECTION_ERROR: break;
    default: return 0;
    }
    Transport *t=lws_context_user(lws_get_context(w));
    Desk *d=t->desk;
    Time now=utc_ms();
    if(event==LWS_CALLBACK_CLIENT_ESTABLISHED){
        t->conn=w; t->dialing=false; t->next=0; t->bytes=0;
        t->opened=t->last=t->ping=now;
        d->connected=true;
        report(d,-1,"Connected","Kraken derivatives public stream",0,0,0,0);
        lws_callback_on_writable(w);
    }else if(event==LWS_CALLBACK_CLIENT_WRITEABLE){
        const char *msg=t->next<3?requests[t->next++]:"{\"method\":\"ping\"}";
        unsigned char buf[LWS_PRE+256];
        size_t n=strlen(msg);
        memcpy(buf+LWS_PRE,msg,n);
        if(lws_write(w,buf+LWS_PRE,n,LWS_WRITE_TEXT)!=(int)n) return -1;
        if(t->next<3) lws_callback_on_writable(w);
    }else if(event==LWS_CALLBACK_CLIENT_RECEIVE){
        t->last=now;
        if(size>sizeof t->frame-t->bytes) return -1;
        memcpy(t->frame+t->bytes,input,size);
        t->bytes+=size;
        if(lws_is_final_fragment(w)&&!lws_remaining_packet_payload(w)){
            if(!dispatch(d,now,t->frame,t->bytes)) return -1;
            t->bytes=0;
            evaluate(d,now);
            data_benchmarks(d);
        }
    }else lost(t);
    return 0;
}
static void pulse(lws_sorted_usec_list_t *s) {
    Transport *t=(Transport *)((char *)s - offsetof(Transport,timer));
    lws_sul_schedule(t->ctx,0,s,pulse,50000);
}
static void connect_if_needed(Transport *t,Time now) {
    if(t->conn){
        if(now-t->opened>30000) t->delay=1000;
        if(now-t->ping>=25000){t->ping=now;lws_callback_on_writable(t->conn);}
        bool timeout=now-t->last>10000;
        if(now-t->opened>20000) for(int i=0;i<NPAIR;i++){
            Pair *p=&t->desk->pairs[i];
            timeout|=now-p->book.stamp>20000||now-p->ref.stamp>20000;
        }
        if(timeout) lws_set_timeout(t->conn,PENDING_TIMEOUT_USER_OK,LWS_TO_KILL_ASYNC);
    }else if(!t->dialing&&now>=t->retry){
        struct lws_client_connect_info req={0};
        req.context=t->ctx;
        req.address=req.host=req.origin="uws.kraken.com";
        req.port=443; req.path="/v2/public";
        req.ssl_connection=LCCSCF_USE_SSL;
        req.protocol="public";
        t->dialing=true;
        if(!lws_client_connect_via_info(&req)) lost(t);
    }
}
int serve(Desk *d) {
    static const struct lws_protocols protos[]={
        {.name="public",.callback=handle,.rx_buffer_size=32768},{0}
    };
    Transport t={.desk=d,.delay=1000};
    struct lws_context_creation_info info={0};
    info.port=CONTEXT_PORT_NO_LISTEN;info.protocols=protos;info.user=&t;
    info.options=LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT;info.fd_limit_per_thread=16;
    lws_set_log_level(LLL_ERR|LLL_WARN,NULL);
    signal(SIGINT,finish);signal(SIGTERM,finish);signal(SIGPIPE,SIG_IGN);
    if(!data_start(d)){fprintf(stderr,"Storage or HTTP startup failed\n");return 1;}
    t.ctx=lws_create_context(&info);
    if(!t.ctx){data_stop(d);return 1;}
    lws_sul_schedule(t.ctx,0,&t.timer,pulse,1000);
    Time next=0;
    while(!stopping&&!data_failed()){
        Time now=utc_ms();
        data_pump(d);
        if(d->pairs[0].contract.received) connect_if_needed(&t,now);
        if(lws_service(t.ctx,0)<0) break;
        now=utc_ms();
        if(now-d->now>=100){evaluate(d,now);data_benchmarks(d);}
        if(now>=next){
            push_snapshot(d);
            next=now+1000;
        }
    }
    lws_sul_cancel(&t.timer);
    lws_context_destroy(t.ctx);
    report(d,-1,"Run ended","Positions valued at last available depth",0,0,0,0);
    data_stop(d);
    return stopping&&!data_failed()?0:1;
}
