#include "desk.h"
#include <math.h>
#include <string.h>

void putn(Json *j,const char *k,double x){json_object_object_add(j,k,isfinite(x)?json_object_new_double(x):NULL);}
void puti(Json *j,const char *k,int64_t x){json_object_object_add(j,k,json_object_new_int64(x));}
void putsj(Json *j,const char *k,const char *v){json_object_object_add(j,k,json_object_new_string(v));}
void putb(Json *j,const char *k,bool b){json_object_object_add(j,k,json_object_new_boolean(b));}

static Json *reading(const Reading *r){
    if(!r->at) return NULL;
    Json *v=json_object_new_object();
    puti(v,"at",r->at); puti(v,"side",r->side); putsj(v,"gate",r->gate);
    putn(v,"depletion_per_s",r->depletion); putn(v,"impact_bp",r->impact);
    putn(v,"buy_impact_bp",r->buy_bp); putn(v,"sell_impact_bp",r->sell_bp);
    putn(v,"test_units",r->size); putn(v,"absorption",r->absorption);
    putn(v,"peer_gap_bp",r->lag); putn(v,"recovery",r->recovery);
    putn(v,"bid_refill_ms",r->bid_ms); putn(v,"ask_refill_ms",r->ask_ms);
    putn(v,"gross_bp",r->gross); putn(v,"cost_bp",r->cost); putn(v,"net_bp",r->net);
    if(r->model_id){
        puti(v,"model_id",r->model_id);putn(v,"model_move_bp",r->prediction);
        putn(v,"model_threshold_bp",r->threshold);
    }
    return v;
}

Json *summary(const Desk *d,int64_t run) {
    Json *j=json_object_new_object(),*instruments=json_object_new_array(),*events=json_object_new_array();
    putsj(j,"mode",run?"paper":"replay"); putsj(j,"product","linear_perpetual");
    putsj(j,"strategy","dual-research-7");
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
        putn(m,"range_5m_bp",s->slow_range[0]);putn(m,"range_15m_bp",s->slow_range[1]);
        puti(m,"observed",s->observed); puti(m,"positive",s->positive); puti(m,"probes",s->setups);
        putn(m,"recent_net_bp",s->observed?s->mean_net:NAN);
        json_object_object_add(m,"signal",reading(&s->current));
        json_object_object_add(m,"research",study_json(&p->progress));
        json_object_object_add(m,"last_trial",p->study.tested?study_json(&p->study):NULL);
        putb(m,"adaptive",using_model(p,d->now));
        Json *decision=json_object_new_object();
        putsj(decision,"strategy",using_model(p,d->now)?"validated_model":"baseline");
        if(d->discretionary)putsj(decision,"strategy","manual_discretionary");
        puti(decision,"side",s->direction);
        putsj(decision,"action",x->order?(x->reduce?"exit_pending":"entry_pending"):
            x->units?"hold":"wait");
        putsj(decision,"reason",p->gate);
        putb(decision,"baseline_paused",s->observed>=12&&s->mean_net<=0);
        puti(decision,"entries_queued",p->decisions.queued);
        puti(decision,"entries_cancelled",p->decisions.cancelled);
        puti(decision,"entries_rejected",p->decisions.rejected);
        puti(decision,"entry_fills",p->decisions.entry_fills);
        puti(decision,"exit_fills",p->decisions.exit_fills);
        json_object_object_add(m,"decision",decision);
        json_object_object_add(m,"opportunity_funnel",funnel_json(&p->opportunities,&p->decisions,p->pos.roundtrips));
        puti(m,"position_model",x->units?x->model_id:0);
        double stop,target;
        int hold;
        exit_limits(p,d->now,&stop,&target,&hold);
        putn(m,"stop_bp",x->units?x->stop_bp:stop);
        putn(m,"target_bp",x->units?x->target_bp:target);
        puti(m,"hold_s",x->units?x->hold_s:hold);
        for(int k=0;k<2;k++){
            const Forecast *f=&s->checks[k];
            Json *check=json_object_new_object();
            puti(check,"completed",f->completed);
            puti(check,"positive",f->positive);
            puti(check,"missed",f->missed);
            putb(check,"pending",f->pending.at!=0);
            putn(check,"projected_bp",f->completed?f->mean_projection:NAN);
            putn(check,"return_bp",f->completed?f->mean_return:NAN);
            json_object_object_add(m,k?"above_cost":"below_cost",check);
        }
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
        if(*e->request_id)putsj(v,"request_id",e->request_id);
        putn(v,"units",e->units);putn(v,"price",e->price);putn(v,"fee",e->fee);
        bool diagnostic=!strcmp(e->kind,"Observation")||!strcmp(e->kind,"Forecast");
        putn(v,diagnostic?"return_bp":"pnl",e->pnl);
        if(e->signal.at) json_object_object_add(v,"signal",reading(&e->signal));
        json_object_array_add(events,v);
    }
    json_object_object_add(j,"markets",instruments);
    json_object_object_add(j,"events",events);
    return j;
}
