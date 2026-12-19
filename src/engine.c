#include "engine.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

Config config_default(void) {
    return (Config){.capital=10000, .fee_bps=80, .slippage_bps=2,
        .max_position_usd=1000, .risk_pct=0.25, .max_spread_bps=8,
        .edge_buffer_bps=5, .stop_bps=35, .take_bps=220, .max_drawdown_pct=3,
        .warmup_seconds=30, .max_hold_seconds=120, .cooldown_seconds=15, .stale_ms=5000,
        .decision_ms=100, .fill_latency_ms=100};
}
static bool number(const char *name, double *out, double lo, double hi) {
    const char *v=getenv(name); if (!v) return true;
    char *end; errno=0; double x=strtod(v,&end);
    if (errno || end==v || *end || !isfinite(x) || x<lo || x>hi) {
        fprintf(stderr,"Invalid %s (expected %.2f..%.2f)\n",name,lo,hi); return false;
    }
    *out=x; return true;
}
bool config_load(Config *c) {
    bool ok=true;
#define N(name,field,lo,hi) ok=number(name,&c->field,lo,hi)&&ok
    N("INITIAL_CAPITAL",capital,100,1e9); N("TAKER_FEE_BPS",fee_bps,0,200);
    N("SLIPPAGE_BPS",slippage_bps,0,100); N("MAX_POSITION_USD",max_position_usd,10,1e8);
    N("RISK_PER_TRADE_PCT",risk_pct,0.01,5); N("MAX_SPREAD_BPS",max_spread_bps,0.01,100);
    N("EDGE_BUFFER_BPS",edge_buffer_bps,0,1000); N("STOP_BPS",stop_bps,1,1000);
    N("TAKE_PROFIT_BPS",take_bps,1,5000); N("MAX_DRAWDOWN_PCT",max_drawdown_pct,0.1,50);
#undef N
    const char *names[]={"WARMUP_SECONDS","MAX_HOLD_SECONDS","COOLDOWN_SECONDS","STALE_MS","DECISION_MS","FILL_LATENCY_MS"};
    int *fields[]={&c->warmup_seconds,&c->max_hold_seconds,&c->cooldown_seconds,&c->stale_ms,&c->decision_ms,&c->fill_latency_ms};
    double lows[]={10,5,0,1000,1,1}, highs[]={600,3600,3600,30000,1000,10000};
    for (int i=0;i<6;i++) { double x=*fields[i]; if(!number(names[i],&x,lows[i],highs[i]) || floor(x)!=x) ok=false; else *fields[i]=(int)x; }
    return ok;
}
int market_index(const char *s) { if(!s)return -1; return !strcmp(s,"BTC/USD")?0:!strcmp(s,"ETH/USD")?1:-1; }
void engine_init(Engine *e, Config c) {
    memset(e,0,sizeof(*e)); e->config=c; e->cash=e->equity=e->peak=c.capital;
    strcpy(e->markets[0].symbol,"BTC/USD"); strcpy(e->markets[1].symbol,"ETH/USD");
    for(int i=0;i<ASSETS;i++) strcpy(e->markets[i].gate,"waiting for feed");
}
void engine_event(Engine *e,const char *kind,const char *message) {
    Event *v=&e->events[e->event_seq%LOG_CAP]; v->seq=++e->event_seq; v->ts=e->now;
    snprintf(v->kind,sizeof(v->kind),"%s",kind); snprintf(v->message,sizeof(v->message),"%s",message);
}
bool engine_quote(Engine *e,int i,Quote q) {
    if(i<0||i>=ASSETS || !isfinite(q.bid)||!isfinite(q.ask)||!isfinite(q.bid_qty)||!isfinite(q.ask_qty)
       ||q.bid<=0||q.ask<q.bid||q.ask>1e12||q.bid_qty<=0||q.ask_qty<=0||q.bid_qty>1e12||q.ask_qty>1e12||q.ts<=0||q.ts<e->markets[i].quote.ts) return false;
    e->markets[i].quote=q; return true;
}
void engine_trade(Engine *e,int i,double qty,bool buy) {
    if(i<0||i>=ASSETS||!isfinite(qty)||qty<=0||qty>1e9)return;
    if(buy)e->markets[i].buy_volume+=qty; else e->markets[i].sell_volume+=qty;
}
static void reset_signal(Market *m) {
    m->samples=0; m->warmup_since=0; m->fast=m->slow=m->last_mid=0; m->variance=m->flow=m->drift_bps=0;
    m->buy_volume=m->sell_volume=0; m->pending=0;
}
void engine_disconnect(Engine *e) {
    e->connected=e->exchange_online=false;
    for(int i=0;i<ASSETS;i++) { reset_signal(&e->markets[i]); e->markets[i].was_fresh=false; }
}
double engine_liquidation(const Engine *e,int i) {
    const Market *m=&e->markets[i];
    return m->qty*m->quote.bid*(1-e->config.slippage_bps/10000)*(1-e->config.fee_bps/10000);
}
static void mark(Engine *e) {
    e->equity=e->cash;
    for(int i=0;i<ASSETS;i++)e->equity+=engine_liquidation(e,i);
    e->peak=fmax(e->peak,e->equity);
    double dd=100*(e->peak-e->equity)/e->peak;
    e->max_drawdown=fmax(e->max_drawdown,dd);
    if(dd>=e->config.max_drawdown_pct && !e->halted) {
        e->halted=true; engine_event(e,"risk_halt","Drawdown limit reached; entries disabled for this session, exits remain active");
    }
}
static void fill(Engine *e,int i,int side,const char *reason) {
    Market *m=&e->markets[i]; const Config *c=&e->config;
    double price=(side>0?m->quote.ask*(1+c->slippage_bps/10000):m->quote.bid*(1-c->slippage_bps/10000));
    double qty=0, pnl=0;
    if(side>0) {
        /* Budget for the stop, both fees, slippage and spread, not just price movement. */
        double loss_fraction=(c->stop_bps+2*c->fee_bps+2*c->slippage_bps+m->spread_bps)/10000;
        double notional=fmin(c->max_position_usd,e->equity*c->risk_pct/100/loss_fraction);
        notional=fmin(notional,e->cash/(1+c->fee_bps/10000));
        qty=fmin(notional/price,m->quote.ask_qty*0.1);
        qty=floor(qty*1e8)/1e8;
        if(qty*price<5) { engine_event(e,"order_rejected","Entry below $5 simulated minimum or insufficient top-of-book liquidity"); return; }
    } else qty=fmin(m->qty,m->quote.bid_qty*0.1);
    if(qty<=0)return;
    double fee=qty*price*c->fee_bps/10000;
    if(side>0) {
        e->cash-=qty*price+fee; m->qty=qty; m->entry=price; m->entry_fees=fee;
        m->high=price; m->opened_at=e->now; e->trade_pnl[i]=0;
    } else {
        double allocated=m->entry_fees*qty/m->qty;
        pnl=qty*(price-m->entry)-allocated-fee;
        e->cash+=qty*price-fee; e->realized+=pnl; m->realized+=pnl;
        m->entry_fees-=allocated; m->qty-=qty; e->trade_pnl[i]+=pnl;
        if(m->qty<1e-10) {
            m->qty=0; m->entry_fees=0; e->closed++;
            if(e->trade_pnl[i]>0) {e->wins++; e->gross_profit+=e->trade_pnl[i];}
            else e->gross_loss-=e->trade_pnl[i];
            m->cooldown_until=e->now+(int64_t)c->cooldown_seconds*1000;
        }
    }
    e->fees+=fee; m->fees+=fee;
    Fill *f=&e->fills[e->fill_seq%LOG_CAP]; f->seq=++e->fill_seq; f->ts=e->now; f->asset=i;
    f->qty=qty; f->price=price; f->fee=fee; f->pnl=pnl;
    snprintf(f->side,sizeof(f->side),"%s",side>0?"BUY":"SELL");
    snprintf(f->reason,sizeof(f->reason),"%s",reason);
    char msg[160]; snprintf(msg,sizeof(msg),"%s %s %.8f @ %.2f; fee $%.4f; %s",f->side,m->symbol,qty,price,fee,reason);
    engine_event(e,"paper_fill",msg);
}
static bool entry_ok(const Engine *e,const Market *m) {
    return !e->halted && !m->qty && m->warmup_since && e->now-m->warmup_since>=(int64_t)e->config.warmup_seconds*1000
        && e->now>=m->cooldown_until && m->spread_bps<=e->config.max_spread_bps
        && m->edge_bps>=e->config.edge_buffer_bps && m->score>0.35 && m->drift_bps>0 && m->flow>0.1;
}
static void queue(Engine *e,Market *m,int side,const char *why) {
    m->pending=side; m->pending_at=e->now;
    snprintf(m->pending_reason,sizeof(m->pending_reason),"%s",why);
    char msg[160]; snprintf(msg,sizeof(msg),"%s %s queued: %s",m->symbol,side>0?"BUY":"SELL",why);
    engine_event(e,"signal",msg);
}
void engine_step(Engine *e,int64_t now) {
    if(now<=e->last_step)return;
    bool gap=e->last_step && now-e->last_step>e->config.stale_ms;
    double dt=e->last_step?(now-e->last_step)/1000.0:e->config.decision_ms/1000.0;
    double af=1-pow(0.6,dt),as=1-pow(0.92,dt),av=1-pow(0.9,dt),ad=1-pow(0.8,dt),at=1-pow(0.65,dt);
    e->now=now; e->last_step=now;
    mark(e);
    for(int i=0;i<ASSETS;i++) {
        Market *m=&e->markets[i]; const Config *c=&e->config;
        bool fresh=e->connected&&e->exchange_online&&m->quote.ts>0&&now>=m->quote.ts&&now-m->quote.ts<=c->stale_ms;
        if(!fresh || gap) {
            if(m->was_fresh) {char msg[100];snprintf(msg,sizeof(msg),"%s feed stale or interrupted; pending orders cancelled",m->symbol);engine_event(e,"feed_stale",msg);}
            reset_signal(m); m->was_fresh=false; strcpy(m->gate,"stale feed / rewarming");
            continue;
        }
        if(!m->was_fresh) {char msg[80];snprintf(msg,sizeof(msg),"%s receiving fresh quotes",m->symbol);engine_event(e,"feed_ready",msg);}
        m->was_fresh=true;
        double mid=(m->quote.ask+m->quote.bid)/2;
        double ret=m->last_mid?10000*log(mid/m->last_mid):0;
        if(!m->samples) {m->fast=m->slow=mid;m->warmup_since=now;}
        m->fast+=af*(mid-m->fast); m->slow+=as*(mid-m->slow);
        m->variance=(1-av)*m->variance+av*ret*ret/dt;
        m->drift_bps=(1-ad)*m->drift_bps+ad*ret/dt;
        double total=m->buy_volume+m->sell_volume;
        m->flow=(1-at)*m->flow+at*(total?(m->buy_volume-m->sell_volume)/total:0);
        m->pressure=(m->quote.bid_qty-m->quote.ask_qty)/(m->quote.bid_qty+m->quote.ask_qty);
        m->spread_bps=10000*(m->quote.ask-m->quote.bid)/mid;
        double trend=10000*(m->fast-m->slow)/mid;
        double vol=sqrt(m->variance);
        m->score=0.45*tanh(trend/(vol+1))+0.35*m->flow+0.20*m->pressure;
        /* An uncalibrated continuation proxy in bps, NOT an expected-return estimate. */
        double gross=fmax(0,m->drift_bps)*20*fmax(0,m->score)+m->pressure*m->spread_bps/2;
        m->edge_bps=gross-(2*c->fee_bps+2*c->slippage_bps+m->spread_bps);
        m->last_mid=mid; if(m->samples<1000000000)m->samples++; m->buy_volume=m->sell_volume=0;
        if(m->pending && now-m->pending_at>=c->fill_latency_ms && m->quote.ts>m->pending_at) {
            int side=m->pending; m->pending=0;
            if(side<0 && m->qty) {
                fill(e,i,side,m->pending_reason);
                if(m->qty){m->pending=-1;m->pending_at=now;}
            }
            else if(side>0 && entry_ok(e,m)) fill(e,i,side,m->pending_reason);
            else engine_event(e,"order_cancelled","Entry conditions no longer valid at delayed execution");
            mark(e);
        }
        if(m->qty) {
            m->high=fmax(m->high,m->quote.bid);
            double move=10000*(m->quote.bid/m->entry-1);
            const char *why=NULL;
            if(e->halted)why="drawdown exit";
            else if(move<=-c->stop_bps)why="stop loss";
            else if(move>=c->take_bps)why="take profit";
            else if(now-m->opened_at>=(int64_t)c->max_hold_seconds*1000)why="time limit";
            else if(m->score< -0.2)why="signal reversal";
            if(why&&!m->pending)queue(e,m,-1,why);
            strcpy(m->gate,m->pending<0?"exit pending":"position open");
        } else if(entry_ok(e,m)) { if(!m->pending)queue(e,m,1,"cost-adjusted momentum");strcpy(m->gate,"entry pending"); }
        else if(e->halted)strcpy(m->gate,"drawdown halt");
        else if(now-m->warmup_since<(int64_t)c->warmup_seconds*1000)strcpy(m->gate,"warming up");
        else if(now<m->cooldown_until)strcpy(m->gate,"cooldown");
        else if(m->spread_bps>c->max_spread_bps)strcpy(m->gate,"spread too wide");
        else if(m->edge_bps<c->edge_buffer_bps)strcpy(m->gate,"edge below costs");
        else strcpy(m->gate,"waiting for confirmation");
    }
    mark(e);
    int previous=(e->history_next+HISTORY-1)%HISTORY;
    if(!e->history_count || now-e->history[previous].ts>=1000) {
        e->history[e->history_next]=(Point){now,e->equity,e->realized,100*(e->peak-e->equity)/e->peak};
        e->history_next=(e->history_next+1)%HISTORY;
        if(e->history_count<HISTORY)e->history_count++;
    }
}
