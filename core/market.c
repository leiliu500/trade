#include "desk.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

const char *const symbols[NPAIR]={"PF_XBTUSD","PF_ETHUSD"};
static int lookup(const char *s) {
    for(int i=0;i<NPAIR;i++) if(!strcmp(symbols[i],s)) return i;
    return -1;
}
Time utc_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME,&t);
    return t.tv_sec*1000LL+t.tv_nsec/1000000;
}
uint64_t clock_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000000000ULL+t.tv_nsec;
}
Time instant(const char *s) {
    struct tm t={0};
    char *p=strptime(s,"%Y-%m-%dT%H:%M:%S",&t);
    if(!p) return 0;
    int ms=0;
    if(*p=='.'){
        p++;
        if(*p<'0'||*p>'9') return 0;
        int factor=100;
        while(*p>='0'&&*p<='9'){ms+=(*p++-'0')*factor;factor/=10;}
    }
    return !strcmp(p,"Z")?1000LL*timegm(&t)+ms:0;
}
double scalar(Json *o,const char *k) {
    Json *v=field(o,k);
    return (json_object_is_type(v,json_type_int)||json_object_is_type(v,json_type_double))?
        json_object_get_double(v):NAN;
}
static bool in(double x,double min,double max){return x>=min&&x<=max;}
bool parse_instruments(Json *root,Time now,Instrument *out) {
    Instrument found[NPAIR]={0};
    Json *a=field(root,"instruments");
    if(strcmp(word(root,"result"),"success")||!json_object_is_type(a,json_type_array)) return false;
    for(size_t j=0;j<json_object_array_length(a);j++){
        Json *r=json_object_array_get_idx(a,j);
        int i=lookup(word(r,"symbol"));
        if(i<0) continue;
        Instrument *c=found+i;
        double precision=scalar(r,"contractValueTradePrecision");
        c->tick=scalar(r,"tickSize");
        c->max_units=scalar(r,"maxPositionSize");
        c->multiplier=scalar(r,"contractSize");
        if(c->received||strcmp(word(r,"type"),"flexible_futures")||strcmp(word(r,"quote"),"USD")||
            c->multiplier!=1||!in(precision,0,8)||trunc(precision)!=precision||
            !in(c->tick,1e-6,100)||!in(c->max_units,1e-6,1e8)) return false;
        c->lot=pow(10,-precision);
        c->enabled=json_object_get_boolean(field(r,"tradeable"))&&!json_object_get_boolean(field(r,"suspended"))&&
            !json_object_get_boolean(field(r,"postOnly"))&&!json_object_get_boolean(field(r,"isExpired"));
        Json *levels=field(r,"marginLevels");
        if(!json_object_is_type(levels,json_type_array)) return false;
        c->count=(int)json_object_array_length(levels);
        if(c->count<1||c->count>BAND_MAX) return false;
        for(int k=0;k<c->count;k++){
            Json *b=json_object_array_get_idx(levels,k);
            Band z={scalar(b,"numNonContractUnits"),scalar(b,"initialMargin"),scalar(b,"maintenanceMargin")};
            if(!in(z.initial,1e-6,1)||!in(z.maintenance,1e-6,z.initial)||!isfinite(z.usd)||
               (!k?z.usd!=0:z.usd<=c->bands[k-1].usd||z.initial<c->bands[k-1].initial||z.maintenance<c->bands[k-1].maintenance)) return false;
            c->bands[k]=z;
        }
        c->received=now;
    }
    if(!found[0].received||!found[1].received) return false;
    memcpy(out,found,sizeof found);
    return true;
}

// Keep intermediate levels until the entire delta has been applied. Updates
// can insert first and remove an old level later in the same message.
static int merge(Level *dst,int n,Json *changes,int order,const Instrument *spec) {
    if(!changes) return n;
    if(!json_object_is_type(changes,json_type_array)||json_object_array_length(changes)>256) return -1;
    Level work[DEPTH+256];
    memcpy(work,dst,sizeof(Level)*n);
    for(size_t k=0;k<json_object_array_length(changes);k++){
        Json *j=json_object_array_get_idx(changes,k);
        double p=scalar(j,"price"),q=scalar(j,"qty");
        if(!in(p,spec->tick,1e8)||!in(q,0,1e7)||
            fabs(p/spec->tick-round(p/spec->tick))>1e-6||
            fabs(q/spec->lot-round(q/spec->lot))>1e-6) return -1;
        int at=0;
        while(at<n&&(work[at].px-p)*order<0) at++;
        if(at<n&&work[at].px==p){
            if(q==0){--n;memmove(work+at,work+at+1,(n-at)*sizeof *work);}
            else work[at].units=q;
        }else if(q>0){
            memmove(work+at+1,work+at,(n-at)*sizeof *work);
            work[at]=(Level){p,q}; n++;
        }
    }
    if(n>DEPTH) n=DEPTH;
    memcpy(dst,work,n*sizeof *dst);
    return n;
}
static bool depth(Pair *p,Json *r,bool snapshot,Time ts) {
    Depth *d=&p->book;
    const Instrument *spec=&p->contract;
    if(!spec->received||(!snapshot&&!d->synced)) return false;
    Depth next=snapshot?(Depth){0}:*d;
    next.nb=merge(next.bid,next.nb,field(r,"bids"),-1,spec);
    next.na=merge(next.ask,next.na,field(r,"asks"),1,spec);
    if(next.nb<1||next.na<1||next.ask[0].px<=next.bid[0].px) return false;
    // Both PF contracts use powers of ten. Integer ticks/lots preserve trailing zeros.
    char buf[1024];
    size_t used=0;
    for(int side=0;side<2;side++){
        Level *l=side?next.bid:next.ask;
        for(int k=0;k<(side?next.nb:next.na);k++){
            int len=snprintf(buf+used,sizeof buf-used,"%lld%lld",llround(l[k].px/spec->tick),llround(l[k].units/spec->lot));
            if(len<0||(size_t)len>=sizeof buf-used) return false;
            used+=(size_t)len;
        }
    }
    if(scalar(r,"checksum")!=(double)crc32(0,(const Bytef *)buf,used)) return false;
    next.updates=d->updates+1;next.stamp=ts;next.synced=true;
    *d=next;
    return true;
}

static bool message(Desk *d,Json *o) {
    if(!strcmp(word(o,"method"),"subscribe")) {
        if(json_object_get_boolean(field(o,"success"))) return true;
        report(d,-1,"Subscription error",word(o,"error"),0,0,0,0);
        return false;
    }
    Json *list=field(o,"data");
    const char *channel=word(o,"channel");
    if(!strcmp(channel,"heartbeat")||!strcmp(word(o,"method"),"pong")) return true;
    if(!json_object_is_type(list,json_type_array)) return false;
    bool snap=!strcmp(word(o,"type"),"snapshot");
    for(size_t n=0;n<json_object_array_length(list);n++){
        Json *r=json_object_array_get_idx(list,n);
        if(!strcmp(channel,"status")){
            const char *status=word(r,"futures_exchange");
            if(!*status) continue;
            d->online=!strcmp(status,"online");
            report(d,-1,"Exchange",status,0,0,0,0);
            if(!d->online) return false;
            continue;
        }
        int i=lookup(word(r,"symbol"));
        if(i<0) continue;
        Pair *p=&d->pairs[i];
        Time ts=instant(word(r,"timestamp"));
        if(!ts||ts>d->now+1500) return false;
        if(ts>d->now) ts=d->now;
        if(!strcmp(channel,"book")){
            if(!depth(p,r,snap,ts)){
                report(d,i,"Book reset","Invalid depth or checksum. Requesting a new snapshot.",0,0,0,0);
                return false;
            }
        }else if(!strcmp(channel,"ticker")){
            Reference ref={.stamp=ts,.end=instant(word(r,"next_funding_rate_time")),
                .mark=scalar(r,"mark"),.hourly_usd=scalar(r,"funding_rate"),
                .hourly_rate=scalar(r,"relative_funding_rate"),.interest=scalar(r,"open_interest"),
                .suspended=json_object_get_boolean(field(r,"suspended"))||json_object_get_boolean(field(r,"post_only"))};
            if(ts<p->ref.stamp) continue;
            if(ref.suspended) p->ref.suspended=true;
            if(!in(ref.mark,1,1e8)||!in(fabs(ref.hourly_rate),0,.01)||!in(fabs(ref.hourly_usd),0,ref.mark*.02)||
                ref.end<=ts||ref.end-ts>HOUR||ref.end%HOUR) continue;
            reference(d,i,ref);
        }else if(!strcmp(channel,"trade")&&!snap&&d->now-ts<=MAX_AGE){
            int64_t id=json_object_get_int64(field(r,"trade_id"));
            const char *side=word(r,"side");
            double q=scalar(r,"qty");
            if(id<=p->trade_id||!in(q,1e-9,1e8)||(strcmp(side,"buy")&&strcmp(side,"sell"))) continue;
            p->trade_id=id; p->trade_count++;
            flow_tick(p,d->now,!strcmp(side,"buy")?q:-q);
        }
    }
    return true;
}
bool dispatch(Desk *d,Time now,const char *line,size_t len) {
    if(len>262144) return false;
    if(now<d->now) return false;
    d->now=now;
    json_tokener *tok=json_tokener_new();
    Json *j=json_tokener_parse_ex(tok,line,(int)len);
    bool valid=json_tokener_get_error(tok)==json_tokener_success&&json_object_is_type(j,json_type_object);
    bool ok=valid&&message(d,j);
    json_object_put(j);json_tokener_free(tok);
    if(!ok) disconnect_feed(d);
    return ok;
}
