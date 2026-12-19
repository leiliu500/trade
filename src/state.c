#include "app.h"
#include <time.h>
#include <math.h>
int64_t wall_ms(void) {struct timespec t;clock_gettime(CLOCK_REALTIME,&t);return (int64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
uint64_t mono_ns(void) {struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;}
static void num(json_object *o,const char *k,double v){json_object_object_add(o,k,isfinite(v)?json_object_new_double(v):NULL);}
static void integer(json_object *o,const char *k,int64_t v){json_object_object_add(o,k,json_object_new_int64(v));}
static void str(json_object *o,const char *k,const char *v){json_object_object_add(o,k,json_object_new_string(v));}
static void boolean(json_object *o,const char *k,bool v){json_object_object_add(o,k,json_object_new_boolean(v));}
json_object *app_snapshot(const App *a,bool history) {
    const Engine *e=&a->engine; json_object *o=json_object_new_object();
    integer(o,"session",a->session); integer(o,"timestamp",e->now);str(o,"mode",a->mode);
    str(o,"strategy_version","pulse-multiwindow-v2");
    str(o,"opportunity_version","volatility-opportunities-v1");
    boolean(o,"connected",e->connected);boolean(o,"exchange_online",e->exchange_online);
    boolean(o,"database_ok",a->db_ok);boolean(o,"halted",e->halted);boolean(o,"running",a->running);
    num(o,"initial_capital",e->config.capital);num(o,"cash",e->cash);num(o,"equity",e->equity);
    num(o,"net_pnl",e->equity-e->config.capital);num(o,"realized_pnl",e->realized);
    num(o,"unrealized_pnl",e->equity-e->config.capital-e->realized);num(o,"fees",e->fees);
    num(o,"max_drawdown_pct",e->max_drawdown);num(o,"return_pct",100*(e->equity/e->config.capital-1));
    integer(o,"closed_trades",e->closed);integer(o,"fills_count",e->fill_seq);
    num(o,"compute_last_us",e->last_ns/1000.0);num(o,"compute_max_us",e->max_ns/1000.0);
    num(o,"compute_mean_us",e->steps?(double)e->total_ns/e->steps/1000:0);integer(o,"decisions",e->steps);
    integer(o,"engine_bytes",sizeof(Engine));integer(o,"queue_capacity",QUEUE_CAP);
    if(e->closed)num(o,"win_rate",100.0*e->wins/e->closed);else json_object_object_add(o,"win_rate",NULL);
    if(e->gross_loss>0)num(o,"profit_factor",e->gross_profit/e->gross_loss);else json_object_object_add(o,"profit_factor",NULL);
    json_object *cfg=json_object_new_object();
#define C(field) num(cfg,#field,e->config.field)
    C(capital);C(fee_bps);C(slippage_bps);C(max_position_usd);C(risk_pct);C(max_spread_bps);
    C(edge_buffer_bps);C(stop_bps);C(take_bps);C(max_drawdown_pct);C(warmup_seconds);C(max_hold_seconds);C(cooldown_seconds);C(stale_ms);C(decision_ms);C(fill_latency_ms);
#undef C
    json_object_object_add(o,"config",cfg);
    json_object *markets=json_object_new_array();
    for(int i=0;i<ASSETS;i++) {
        const Market *m=&e->markets[i];json_object *v=json_object_new_object();
        str(v,"symbol",m->symbol);str(v,"gate",m->gate);num(v,"bid",m->quote.bid);num(v,"ask",m->quote.ask);
        num(v,"bid_qty",m->quote.bid_qty);num(v,"ask_qty",m->quote.ask_qty);integer(v,"quote_ts",m->quote.ts);
        boolean(v,"fresh",m->was_fresh&&e->connected);num(v,"spread_bps",m->spread_bps);
        num(v,"pressure",m->pressure);num(v,"flow",m->flow);num(v,"drift_bps",m->drift_bps);
        num(v,"flow_slow",m->flow_slow);num(v,"flow_alignment",m->flow_alignment);
        num(v,"quote_response",m->quote_response);num(v,"micro_fast_bps",m->micro_fast_bps);num(v,"micro_slow_bps",m->micro_slow_bps);
        num(v,"micro_signal",m->micro_signal);num(v,"drift_slow_bps",m->drift_slow_bps);num(v,"drift_agreement",m->drift_agreement);
        num(v,"freshness",m->freshness);num(v,"cost_bps",m->cost_bps);num(v,"cost_coverage",m->coverage);
        if(m->last_flow_event)integer(v,"trade_age_ms",e->now-m->last_flow_event);else json_object_object_add(v,"trade_age_ms",NULL);
        const Opportunity *p=&m->opportunity;
        json_object *research=json_object_new_object();boolean(research,"ready",p->ready);
        str(research,"candidate",opportunity_name(p->kind));integer(research,"candidates",p->candidates);integer(research,"cost_blocked",p->cost_blocked);
        num(research,"momentum_30_bps",p->momentum_30);num(research,"efficiency_30",p->efficiency_30);
        num(research,"range_120_bps",p->range_120);num(research,"required_move_bps",p->required_move);num(research,"range_coverage",p->range_coverage);
        num(research,"breakout_60_bps",p->breakout_60);num(research,"recovery",p->recovery);
        num(research,"volatility_30_bps",p->volatility_30);num(research,"momentum_threshold_bps",p->momentum_threshold);
        num(research,"breakout_threshold_bps",p->breakout_threshold);num(research,"recovery_threshold_bps",p->recovery_threshold);
        str(research,"status",!p->ready?"collecting 120s of quotes":p->range_coverage<1?"observed range below costs":"research only; requires validation");
        json_object_object_add(v,"opportunity",research);
        num(v,"score",m->score);num(v,"edge_bps",m->edge_bps);num(v,"qty",m->qty);num(v,"entry",m->entry);
        num(v,"realized_pnl",m->realized);num(v,"unrealized_pnl",engine_liquidation(e,i)-m->qty*m->entry-m->entry_fees);
        integer(v,"samples",m->samples);integer(v,"pending",m->pending);json_object_array_add(markets,v);
    }
    json_object_object_add(o,"markets",markets);
    json_object *fills=json_object_new_array(),*events=json_object_new_array(),*points=json_object_new_array();
    for(uint64_t n=e->fill_seq>LOG_CAP?e->fill_seq-LOG_CAP:0;n<e->fill_seq;n++) {
        const Fill *f=&e->fills[n%LOG_CAP];json_object *v=json_object_new_object();
        integer(v,"seq",f->seq);integer(v,"timestamp",f->ts);str(v,"symbol",e->markets[f->asset].symbol);
        str(v,"side",f->side);str(v,"reason",f->reason);num(v,"qty",f->qty);num(v,"price",f->price);num(v,"fee",f->fee);num(v,"pnl",f->pnl);
        json_object_array_add(fills,v);
    }
    for(uint64_t n=e->event_seq>LOG_CAP?e->event_seq-LOG_CAP:0;n<e->event_seq;n++) {
        const Event *f=&e->events[n%LOG_CAP];json_object *v=json_object_new_object();
        integer(v,"seq",f->seq);integer(v,"timestamp",f->ts);str(v,"kind",f->kind);str(v,"message",f->message);
        json_object_array_add(events,v);
    }
    if(history)for(int n=0;n<e->history_count;n++) {
        int k=(e->history_next-e->history_count+n+HISTORY)%HISTORY;const Point *p=&e->history[k];
        json_object *v=json_object_new_object();integer(v,"timestamp",p->ts);num(v,"equity",p->equity);num(v,"realized",p->realized);num(v,"drawdown",p->drawdown);json_object_array_add(points,v);
    }
    json_object_object_add(o,"fills",fills);json_object_object_add(o,"events",events);
    if(history)json_object_object_add(o,"history",points);else json_object_put(points);
    return o;
}
