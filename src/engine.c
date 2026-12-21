#include "perp.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static double clamp(double x,double lo,double hi) { return fmin(hi,fmax(lo,x)); }
const char *skill_name(int skill) { static const char *names[]={"pulse","recoil","explore","ai"}; return skill>=0&&skill<SKILLS?names[skill]:"none"; }
Agent agent_for_skill(int skill) { return skill==AI_SKILL?AGENT_AI:skill>=PULSE&&skill<=EXPLORE?AGENT_DETERMINISTIC:AGENT_UNKNOWN; }
const char *agent_name(Agent agent) { return agent==AGENT_DETERMINISTIC?"deterministic":agent==AGENT_AI?"ai":"unknown"; }
const char *ai_influence_name(AIInfluence influence) {
    static const char *names[]={"not_recorded","none","aligned_advice","reduced_size","entry_signal"};
    return influence>=AI_NOT_RECORDED&&influence<=AI_ENTRY_SIGNAL?names[influence]:"not_recorded";
}
void engine_init(Engine *e, const Config *c) {
    memset(e,0,sizeof(*e)); e->version=STATE_VERSION;
    e->balance=e->peak=e->day_start_equity=c->initial_balance;
}
double engine_equity(const Engine *e, double mark) { return e->balance+e->side*e->qty*(mark-e->entry_price); }
bool tick_valid(const Tick *t, const Config *c, uint64_t last_ms) {
    return t->time_ms>last_ms && t->time_ms>0 &&
        (t->time_ms<=t->received_ms ? t->received_ms-t->time_ms<=(uint64_t)c->stale_ms : t->time_ms-t->received_ms<=1000) &&
        isfinite(t->bid)&&isfinite(t->ask)&&isfinite(t->bid_size)&&isfinite(t->ask_size)&&
        isfinite(t->mark)&&isfinite(t->funding_hourly)&&t->bid>0&&t->ask>=t->bid&&
        t->mark>0&&t->bid_size>0&&t->ask_size>0&&fabs(t->funding_hourly)<=.1;
}
static void features_update(Features *f,const Knowledge *k,const Tick *t,uint64_t dt,bool first) {
    double mid=t->bid+(t->ask-t->bid)*.5;
    double old=f->mid;
    f->mid=mid; f->spread_bps=(t->ask-t->bid)/mid*10000;
    f->pressure=(t->bid_size-t->ask_size)/(t->bid_size+t->ask_size);
    if(first) { f->fast=f->slow=mid; f->vol=.1; }
    else {
        f->fast+=(1-exp(-(double)dt/k->fast_ms))*(mid-f->fast);
        f->slow+=(1-exp(-(double)dt/k->slow_ms))*(mid-f->slow);
        double move=fabs(mid/old-1)*10000;
        f->vol+=(1-exp(-(double)dt/k->vol_ms))*(move-f->vol);
    }
    double noise=fmax(.1,f->vol);
    double trend=(f->fast-f->slow)/mid*10000/noise;
    f->pulse=tanh(k->pulse_momentum_weight*trend+k->pulse_pressure_weight*2*f->pressure);
    double stretch=(mid-f->slow)/mid*10000/noise;
    f->recoil=-tanh(stretch/3)*(1-fabs(f->pressure));
}
static Event idle(const char *reason, uint64_t time_ms) {
    Event v={.time_ms=time_ms,.skill=-1,.ai_influence=AI_NONE}; snprintf(v.reason,sizeof(v.reason),"%s",reason); return v;
}
static double execution_price(const Tick *t,const Config *c,const Instrument *i,int side) {
    double px=side>0?t->ask*(1+c->slippage_bps/10000):t->bid*(1-c->slippage_bps/10000);
    return side>0?ceil(px/i->tick_size)*i->tick_size:floor(px/i->tick_size)*i->tick_size;
}
EntryQuality entry_quality(const Features *f,const Config *c,const Instrument *i,const Tick *t,int side,int skill) {
    EntryQuality q={.reason="no_deterministic_signal"};
    if((side!=1&&side!=-1)||f->mid<=0||i->tick_size<=0)return q;
    double entry=execution_price(t,c,i,side),exit=execution_price(t,c,i,-side);
    /* Same-quote round trip includes spread, adverse slippage, rounding and both fees.
       Funding credits never justify an entry. This is a cost hurdle, not a forecast. */
    q.roundtrip_bps=(-side*(exit-entry)+c->fee_bps/10000*(entry+exit))/entry*10000+
        fmax(0,side*t->funding_hourly)*(double)c->max_hold_ms/3600000*10000;
    q.required_bps=q.roundtrip_bps+2;
    if(skill==PULSE)q.movement_bps=side*(f->fast-f->slow)/f->mid*10000;
    else if(skill==RECOIL)q.movement_bps=-side*(f->mid-f->slow)/f->mid*10000;
    q.cost_coverage=q.movement_bps/q.required_bps;
    q.price_confirmation_bps=side*(f->mid-f->fast)/f->mid*10000;
    q.book_support=side*f->pressure;
    q.reason=(skill!=PULSE&&skill!=RECOIL)?"deterministic_exploration_disabled":
        q.cost_coverage<1?"deterministic_cost_gate":
        q.price_confirmation_bps<=0?"deterministic_price_confirmation":
        q.book_support<-.35?"deterministic_book_headwind":"deterministic_quality_pass";
    q.passes=!strcmp(q.reason,"deterministic_quality_pass");
    return q;
}
static Event close_position(Engine *e,const Config *c,const Instrument *i,const Tick *t,const char *reason) {
    uint64_t execution_start=monotonic_ns();
    Event v=idle(reason,t->time_ms); v.kind=2; v.side=-e->side; v.skill=e->entry_skill;
    v.entry_agent=agent_for_skill(e->entry_skill);v.decision_agent=AGENT_DETERMINISTIC;
    v.price=execution_price(t,c,i,v.side); v.qty=e->qty;
    v.fee=v.qty*v.price*c->fee_bps/10000;
    double gross=e->side*e->qty*(v.price-e->entry_price);
    v.net=gross-e->entry_fee-v.fee-e->trade_funding;
    e->balance+=gross-v.fee; e->fees+=v.fee; e->realized+=v.net;
    SkillMemory *m=&e->skills[e->entry_skill]; m->trades++; m->wins+=v.net>0; m->net+=v.net;
    e->side=0; e->qty=0; e->entry_price=0; e->entry_fee=0; e->trade_funding=0;
    e->exits++; e->closed_ms=t->time_ms; v.equity=e->balance;v.execution_ns=monotonic_ns()-execution_start;return v;
}
int deterministic_signal(const Engine *e,const Config *c,const Knowledge *k,const Tick *t,int *skill,double *score,double *scale) {
    int side=0;*skill=-1;*score=0;*scale=1;
    if(!c->deterministic)return 0;
    if(c->pulse&&fabs(e->features.pulse)>=k->pulse_threshold) {*score=e->features.pulse;*skill=PULSE;}
    if(c->recoil&&fabs(e->features.recoil)>=k->recoil_threshold&&fabs(e->features.recoil)>fabs(*score)) {*score=e->features.recoil;*skill=RECOIL;}
    if(*skill>=0)side=*score>0?1:-1;
    if(!side&&c->explore&&t->time_ms-(e->closed_ms?e->closed_ms:e->started_ms)>=(uint64_t)c->explore_ms) {
        *score=e->features.pulse;side=fabs(*score)>.01?(*score>0?1:-1):((e->entries%2)?-1:1);
        *skill=EXPLORE;*scale=k->explore_size;
    }
    return side;
}
Event engine_step(Engine *e, const Config *c, const Knowledge *k,
                  const Instrument *i,const Tick *t,const Advice *a) {
    Event v=idle("hold",t->time_ms);
    if(!tick_valid(t,c,e->last_ms)) { e->blocked++; return idle("invalid_stale_or_duplicate_tick",t->time_ms); }
    if(!isfinite(i->qty_step)||!isfinite(i->tick_size)||i->qty_step<=0||i->tick_size<=0||i->contract_size!=1) {
        e->blocked++; return idle("invalid_instrument",t->time_ms);
    }
    uint64_t dt=e->last_ms?t->time_ms-e->last_ms:0;
    if(!e->started_ms) e->started_ms=t->time_ms;
    features_update(&e->features,k,t,dt,e->ticks==0);
    if(e->side) {
        /* Approximation: last observed hourly relative rate accrues continuously. */
        double charge=e->side*e->qty*e->last_mark*e->last_funding*(double)dt/3600000;
        e->balance-=charge; e->funding+=charge; e->trade_funding+=charge;
    }
    e->last_ms=t->time_ms; e->last_mark=t->mark; e->last_funding=t->funding_hourly; e->ticks++;
    double equity=engine_equity(e,t->mark);
    uint64_t day=t->time_ms/86400000;
    if(e->day!=day) {e->day=day; e->day_start_equity=equity;}
    e->peak=fmax(e->peak,equity);
    if(equity<=e->peak*(1-c->max_drawdown)||equity<=0) e->halted=true;
    bool daily=equity<=e->day_start_equity*(1-c->daily_loss);
    if(t->suspended||t->post_only) {e->blocked++;return idle("market_not_executable",t->time_ms);}
    if(e->side) {
        double exit_px=execution_price(t,c,i,-e->side);
        double pnl_bps=e->side*(exit_px/e->entry_price-1)*10000;
        const char *why=NULL;
        if(e->halted||daily) why="risk_limit";
        else if(pnl_bps<=-c->stop_bps) why="stop_loss";
        else if(pnl_bps>=c->take_bps) why="take_profit";
        else if(t->time_ms-e->opened_ms>=(uint64_t)c->max_hold_ms) why="time_exit";
        /* Exits remain enabled even if agents are disabled or spread is wide. */
        if(why) return close_position(e,c,i,t,why);
        v.equity=equity; return v;
    }
    if(e->halted||daily) {e->blocked++;return idle("risk_limit",t->time_ms);}
    if(!c->deterministic&&!c->ai) return idle("agents_disabled",t->time_ms);
    if(e->ticks<(uint64_t)c->warmup) return idle("warmup",t->time_ms);
    if(e->features.spread_bps>c->max_spread_bps) {e->blocked++;return idle("spread_limit",t->time_ms);}
    if(e->closed_ms&&t->time_ms-e->closed_ms<(uint64_t)c->cooldown_ms) return idle("cooldown",t->time_ms);
    if(fabs(e->features.mid-e->features.slow)/e->features.mid*10000<c->min_move_bps) {e->blocked++;return idle("movement_below_entry_threshold",t->time_ms);}
    int side=0,skill=-1; double score=0,scale=1;AIInfluence influence=AI_NONE;
    bool fresh_ai=c->ai&&a&&a->valid&&a->observed_ms<=t->received_ms&&a->expires_ms>=t->received_ms&&
        a->observed_ms<=t->time_ms&&t->time_ms-a->observed_ms<=(uint64_t)c->ai_ttl_ms;
    side=deterministic_signal(e,c,k,t,&skill,&score,&scale);
    if(fresh_ai&&a->side&&a->confidence>=c->ai_confidence_min) {
        if(!side||c->ai_priority) {side=a->side;skill=AI_SKILL;score=side*a->confidence;scale=1;influence=AI_ENTRY_SIGNAL;}
        else if(side!=a->side) {scale*=.5;influence=AI_REDUCED_SIZE;} /* Disagreement reduces size; AI cannot veto risk exits. */
        else influence=AI_ALIGNED;
    }
    if(!side) return idle(c->ai&&!c->deterministic?"ai_waiting_or_hold":"no_signal",t->time_ms);
    /* Apply after ownership selection: rejected deterministic proposals cannot silently
       turn into AI entries. AI-priority and genuine AI-only proposals retain ownership. */
    if(c->deterministic_cost_gate&&skill!=AI_SKILL) {
        EntryQuality quality=entry_quality(&e->features,c,i,t,side,skill);
        if(!quality.passes) {e->blocked++;return idle(quality.reason,t->time_ms);}
    }
    uint64_t execution_start=monotonic_ns();
    SkillMemory *m=&e->skills[skill];
    double learned=m->trades?clamp((double)(m->wins+1)/(double)(m->trades+2)*2,.5,1.25):1;
    learned=1+c->memory_weight*(learned-1);
    double price=execution_price(t,c,i,side);
    double budget=fmin(c->order_usd*scale*learned,equity*c->leverage*.5);
    double risk_cost=(c->stop_bps+2*c->fee_bps+2*c->slippage_bps)/10000;
    budget=fmin(budget,equity*c->risk_fraction/risk_cost);
    double depth=(side>0?t->ask_size:t->bid_size)*c->max_depth_fraction;
    double qty=floor(fmin(budget/price,depth)/i->qty_step)*i->qty_step;
    double fee=qty*price*c->fee_bps/10000;
    if(!isfinite(qty)||qty<i->qty_step||qty*price/c->leverage+fee>equity) {e->blocked++;return idle("size_or_margin_limit",t->time_ms);}
    e->side=side;e->entry_skill=skill;e->entry_price=price;e->qty=qty;e->entry_fee=fee;
    e->balance-=fee;e->fees+=fee;e->entries++;e->opened_ms=t->time_ms;
    v=idle(skill==EXPLORE?"bounded_exploration":"agent_entry",t->time_ms);
    v.kind=1;v.side=side;v.skill=skill;v.price=price;v.qty=qty;v.fee=fee;v.score=score;
    v.entry_agent=v.decision_agent=agent_for_skill(skill);v.ai_influence=influence;
    v.equity=engine_equity(e,t->mark);v.execution_ns=monotonic_ns()-execution_start;
    if(v.decision_agent==AGENT_AI&&a)v.ai_input_ns=a->input_ns;
    return v;
}
