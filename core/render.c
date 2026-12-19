#include "desk.h"
#include <math.h>
#include <string.h>

void putn(Json *j,const char *k,double x){json_object_object_add(j,k,isfinite(x)?json_object_new_double(x):NULL);}
void puti(Json *j,const char *k,int64_t x){json_object_object_add(j,k,json_object_new_int64(x));}
void putsj(Json *j,const char *k,const char *v){json_object_object_add(j,k,json_object_new_string(v));}
void putb(Json *j,const char *k,bool b){json_object_object_add(j,k,json_object_new_boolean(b));}

Json *options_view(Json *catalog,Json *tickers,Time now) {
    Json *instruments=field(catalog,"instruments"),*rows=field(tickers,"tickers");
    Time stamped=instant(word(tickers,"serverTime"));
    if(!json_object_is_type(instruments,json_type_array)||!json_object_is_type(rows,json_type_array)||
        strcmp(word(catalog,"result"),"success")||strcmp(word(tickers,"result"),"success")||
        stamped<now-90000||stamped>now+3000) return NULL;
    Json *mapping=json_object_new_object(),*chain=json_object_new_array();
    for(size_t k=0;k<json_object_array_length(instruments);k++){
        Json *r=json_object_array_get_idx(instruments,k);
        if(!strcmp(word(r,"type"),"options")&&json_object_get_boolean(field(r,"tradeable"))&&
           !json_object_get_boolean(field(r,"isExpired"))&&!json_object_get_boolean(field(r,"suspended")))
            json_object_object_add(mapping,word(r,"symbol"),json_object_get(r));
    }
    for(size_t k=0;k<json_object_array_length(rows);k++){
        Json *r=json_object_array_get_idx(rows,k);
        const char *symbol=word(r,"symbol");
        Json *spec=field(mapping,symbol);
        if(!spec||json_object_get_boolean(field(r,"suspended"))) continue;
        const char *coin=word(spec,"base"),*type=word(spec,"optionType");
        double strike=scalar(spec,"strikePrice"),mark=scalar(r,"markPrice"),idx=scalar(r,"indexPrice");
        Time expiry=instant(word(spec,"lastTradingTime"));
        if((strcmp(coin,"BTC")&&strcmp(coin,"ETH"))||strcmp(word(spec,"quote"),"USD")||
           (strcmp(type,"call")&&strcmp(type,"put"))||expiry<=now||
           !(idx>0&&strike>0&&mark>=0&&isfinite(idx+strike+mark))) continue;
        Json *v=json_object_new_object(),*greeks=field(r,"greeks");
        putsj(v,"symbol",symbol); putsj(v,"asset",coin); putsj(v,"type",type);
        puti(v,"expiry",expiry); putn(v,"strike",strike); putn(v,"mark",mark); putn(v,"index",idx);
        putn(v,"distance_pct",100*(strike/idx-1));
        double iv=scalar(r,"markIv");
        putn(v,"iv",iv>=0?iv:NAN);
        putn(v,"oi",scalar(r,"openInterest"));putn(v,"volume",scalar(r,"vol24h"));
        const char *names[]={"delta","gamma","theta","vega","rho"};
        for(int h=0;h<5;h++) putn(v,names[h],scalar(greeks,names[h]));
        json_object_array_add(chain,v);
    }
    json_object_put(mapping);
    if(!json_object_array_length(chain)){json_object_put(chain);return NULL;}
    Json *view=json_object_new_object();
    puti(view,"asof",stamped); puti(view,"received",json_object_array_length(rows));
    putb(view,"analytics_only",true);
    json_object_object_add(view,"chain",chain);
    return view;
}

Json *summary(const Desk *d,int64_t run) {
    Json *j=json_object_new_object(),*instruments=json_object_new_array(),*events=json_object_new_array();
    putsj(j,"mode",run?"paper":"replay"); putsj(j,"product","linear_perpetual");
    putsj(j,"strategy","pressure-response-1");
    puti(j,"run",run); puti(j,"now",d->now); puti(j,"start",d->start);
    putb(j,"online",d->online&&d->connected); putb(j,"halted",d->halted);
    putb(j,"liquidating",d->liquidating); putb(j,"incomplete",d->incomplete);
    puti(j,"liquidations",d->liquidations); puti(j,"fills",d->fills);
    putn(j,"deposit",d->cfg.deposit); putn(j,"max_trade",d->cfg.max_trade);
    putn(j,"fee_bp",d->cfg.fee_bp); putn(j,"slip_bp",d->cfg.slip_bp);
    putn(j,"max_leverage",d->cfg.leverage); puti(j,"delay_ms",d->cfg.latency_ms);
    putn(j,"risk_pct",d->cfg.risk_pct); putn(j,"halt_pct",d->cfg.halt_pct);
    putn(j,"wallet",d->wallet); putn(j,"mark_equity",d->balance); putn(j,"equity",d->equity);
    putn(j,"pnl",d->equity-d->cfg.deposit); putn(j,"drawdown_pct",d->worst_dd);
    putn(j,"exposure",d->exposure); putn(j,"initial",d->initial); putn(j,"maintenance",d->maintenance);
    putn(j,"free",d->balance-d->initial); puti(j,"evaluations",d->steps);
    putn(j,"avg_us",d->steps?d->nanos/(1000.0*d->steps):0);
    putn(j,"max_us",d->max_ns/1000.);
    uint64_t cumulative=0;
    for(int k=0;k<16;k++){
        cumulative+=d->latency[k];
        if(cumulative*100>=99*d->steps){putn(j,"p99_bound_us",k==15?d->max_ns/1000.:.25*(1<<k));break;}
    }
    int wins=0,closed=0;
    double paid=0,carry=0,realized=0;
    for(int i=0;i<NPAIR;i++){
        const Pair *p=d->pairs+i;
        const Position *x=&p->pos;
        const Signal *s=&p->s;
        const Instrument *c=&p->contract;
        const Depth *b=&p->book;
        Json *m=json_object_new_object(),*tiers=json_object_new_array();
        putsj(m,"symbol",symbols[i]); putsj(m,"asset",i?"ETH":"BTC"); putsj(m,"gate",p->gate);
        putb(m,"ready",ready(d,i)); putb(m,"synced",b->synced);
        puti(m,"book_ts",b->stamp); puti(m,"mark_ts",p->ref.stamp);
        putn(m,"ask",b->na?b->ask[0].px:NAN); putn(m,"bid",b->nb?b->bid[0].px:NAN);
        puti(m,"books",b->updates); puti(m,"trades",p->trade_count);
        putn(m,"mark",p->ref.stamp?p->ref.mark:NAN); putn(m,"oi",p->ref.stamp?p->ref.interest:NAN);
        putn(m,"rate",p->ref.stamp?p->ref.hourly_rate:NAN); putn(m,"usd_per_hour",p->ref.hourly_usd);
        puti(m,"funding_end",p->ref.end); putn(m,"funding",x->funding); putn(m,"accrued",x->accrued);
        puti(m,"unknown_ms",x->missing_ms);
        putn(m,"tick",c->tick); putn(m,"lot",c->lot); putn(m,"max_units",c->max_units);
        putn(m,"contract_size",c->multiplier); puti(m,"spec_ts",c->received);
        for(int k=0;k<c->count;k++){
            Json *tier=json_object_new_object();
            putn(tier,"usd",c->bands[k].usd); putn(tier,"initial",c->bands[k].initial);
            putn(tier,"maintenance",c->bands[k].maintenance);
            json_object_array_add(tiers,tier);
        }
        json_object_object_add(m,"tiers",tiers);
        putn(m,"units",x->units); putn(m,"entry",x->basis); puti(m,"order",x->order);
        putn(m,"initial",x->initial); putn(m,"maintenance",x->maintenance);
        putn(m,"realized",x->net); putn(m,"unrealized",exit_value(d,i)-x->entry_fee);
        putn(m,"fees",x->paid); putn(m,"liquidation_fee",x->liquidation_fee);
        puti(m,"closed",x->roundtrips); puti(m,"wins",x->wins);
        putn(m,"flow",s->flow); putn(m,"depth",s->depth); putn(m,"range_bp",s->range);
        putn(m,"response",s->response); putn(m,"impulse_bp",s->impulse); putn(m,"cost_bp",s->hurdle);
        puti(m,"observed",s->observed); puti(m,"positive",s->positive); puti(m,"probes",s->setups);
        putn(m,"recent_net_bp",s->observed?s->mean_net:NAN);
        wins+=x->wins; closed+=x->roundtrips; paid+=x->paid; carry+=x->funding; realized+=x->net;
        json_object_array_add(instruments,m);
    }
    puti(j,"wins",wins); puti(j,"closed",closed);
    putn(j,"fees",paid); putn(j,"funding",carry); putn(j,"realized",realized);
    putn(j,"unrealized",d->equity-d->cfg.deposit-realized);
    for(uint64_t n=d->seq>AUDIT?d->seq-AUDIT:0;n<d->seq;n++){
        const Entry *e=&d->events[n%AUDIT];
        Json *v=json_object_new_object();
        puti(v,"seq",e->id);puti(v,"at",e->at);putsj(v,"symbol",e->pair<0?"Account":symbols[e->pair]);
        putsj(v,"kind",e->kind);putsj(v,"note",e->note);
        putn(v,"units",e->units);putn(v,"price",e->price);putn(v,"fee",e->fee);
        putn(v,!strcmp(e->kind,"Observation")?"return_bp":"pnl",e->pnl);
        json_object_array_add(events,v);
    }
    json_object_object_add(j,"markets",instruments);
    json_object_object_add(j,"events",events);
    return j;
}
