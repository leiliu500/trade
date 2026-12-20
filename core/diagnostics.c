#include "desk.h"
#include <string.h>

static const char *const block_keys[OP_COUNT]={
    "disabled","no_validated_model","market_unavailable","input_history",
    "flow_or_size","funding_rollover","absorption","horizon_history",
    "range_below_costs","prediction_below_costs","end_of_replay",
    "position_open","order_pending","cooldown","risk_halt","collateral","family_setup"
};
static const char *const block_labels[OP_COUNT]={
    "Research disabled","No validated model","Market unavailable","Building input history",
    "Fresh flow or size unavailable","Funding rollover","Aggressive flow absorbed","Building horizon history",
    "Range below costs","Prediction below costs","Reserved time for replay exit",
    "Position already open","Order already pending","Cooldown","Risk halt","Collateral unavailable","Waiting for family setup"
};
static const char *const cause_keys[OC_COUNT]={
    "market_unavailable","collateral","risk_halt","model_changed","expired","disabled",
    "range_below_costs","prediction_below_costs","flow_or_size","absorption","funding_rollover",
    "horizon_history","confirmation_lost","lots_or_margin","initial_margin","other","family_setup"
};
int order_cause(const char *note){
    if(!strcmp(note,"Market data unavailable")||!strcmp(note,"Lost market connection")||!strcmp(note,"Replay data gap"))return OC_MARKET;
    if(!strcmp(note,"Collateral check"))return OC_COLLATERAL;
    if(!strcmp(note,"Risk halt"))return OC_RISK;
    if(!strcmp(note,"Active model changed"))return OC_MODEL;
    if(!strcmp(note,"Entry expired"))return OC_EXPIRED;
    if(!strcmp(note,"Research disabled"))return OC_DISABLED;
    if(!strcmp(note,"Range below costs"))return OC_RANGE;
    if(!strcmp(note,"Waiting for family setup"))return OC_SETUP;
    if(!strcmp(note,"Model below costs"))return OC_PREDICTION;
    if(!strcmp(note,"Waiting for fresh flow"))return OC_FLOW;
    if(!strcmp(note,"Aggressive flow absorbed"))return OC_ABSORPTION;
    if(!strcmp(note,"Funding rollover"))return OC_FUNDING;
    if(!strcmp(note,"Building horizon history"))return OC_HORIZON;
    if(!strcmp(note,"Insufficient lots or margin"))return OC_LOTS;
    if(!strcmp(note,"Initial margin check"))return OC_MARGIN;
    return OC_CONFIRMATION;
}
// One first blocking reason per evaluation. Counts describe repeated decisions,
// not unique opportunities or elapsed time. Actual orders come from the ledger.
void observe_opportunity(Desk *d,int i,int blocker,bool usable,bool above,bool signal){
    Pair *p=&d->pairs[i];Funnel *f=&p->opportunities;
    if(!f->evaluated)f->first=d->now;
    f->through=d->now;f->evaluated++;f->usable+=usable;f->above_cost+=above;f->signals+=signal;
    if(blocker<0){
        if(d->halted)blocker=OP_RISK;
        else if(p->pos.units)blocker=OP_POSITION;
        else if(p->pos.order)blocker=OP_PENDING;
        else if(p->pos.cooldown>d->now)blocker=OP_COOLDOWN;
        else for(int j=0;j<NPAIR;j++)if(d->pairs[j].pos.units&&!ready(d,j)){blocker=OP_COLLATERAL;break;}
    }
    if(blocker>=0&&blocker<OP_COUNT)f->blocked[blocker]++;
    else f->entry_ready++;
}
static void add_funnel(Funnel *a,const Funnel *b){
    if(b->evaluated&&(!a->evaluated||b->first<a->first))a->first=b->first;
    if(b->through>a->through)a->through=b->through;
    a->evaluated+=b->evaluated;a->usable+=b->usable;a->above_cost+=b->above_cost;
    a->signals+=b->signals;a->entry_ready+=b->entry_ready;
    for(int k=0;k<OP_COUNT;k++)a->blocked[k]+=b->blocked[k];
}
static void add_execution(Decisions *a,const Decisions *b){
    a->queued+=b->queued;a->cancelled+=b->cancelled;a->rejected+=b->rejected;
    a->entry_fills+=b->entry_fills;a->exit_fills+=b->exit_fills;
    for(int k=0;k<OC_COUNT;k++){a->cancel_causes[k]+=b->cancel_causes[k];a->reject_causes[k]+=b->reject_causes[k];}
}
void search_observe(SearchDiagnostics *d,const CandidateAudit *a){
    d->requested++;
    if(!a->evaluated){d->insufficient_labels++;return;}
    const Score *s=&a->score;
    d->evaluated++;d->invalid+=!s->valid;
    d->with_signals+=s->funnel.signals>0;d->with_orders+=s->execution.queued>0;
    d->with_fills+=s->execution.entry_fills>0;d->with_trades+=s->trades>0;
    d->profitable+=s->valid&&s->trades>0&&s->net>0;
    d->completed+=s->trades;add_funnel(&d->funnel,&s->funnel);add_execution(&d->execution,&s->execution);
}
Json *funnel_json(const Funnel *f,const Decisions *d,int closed){
    Json *o=json_object_new_object(),*blocks=json_object_new_array();
    puti(o,"evaluations",f->evaluated);puti(o,"usable_inputs",f->usable);
    puti(o,"predictions_above_costs",f->above_cost);puti(o,"entry_signals",f->signals);
    puti(o,"entry_ready_checks",f->entry_ready);puti(o,"entries_queued",d->queued);
    puti(o,"entry_fills",d->entry_fills);puti(o,"exit_fills",d->exit_fills);puti(o,"completed_trades",closed);
    puti(o,"entries_cancelled",d->cancelled);puti(o,"entries_rejected",d->rejected);
    puti(o,"first_ms",f->first);puti(o,"through_ms",f->through);
    int top=-1;
    for(int k=0;k<OP_COUNT;k++){
        if(!f->blocked[k])continue;
        Json *v=json_object_new_object();putsj(v,"key",block_keys[k]);putsj(v,"label",block_labels[k]);puti(v,"count",f->blocked[k]);
        json_object_array_add(blocks,v);
        if(f->blocked[k]&&(top<0||f->blocked[k]>f->blocked[top]))top=k;
    }
    putsj(o,"top_blocker",top>=0?block_keys[top]:"none");
    putsj(o,"top_blocker_label",top>=0?block_labels[top]:f->evaluated?"No blocking gate recorded":"No evaluations yet");
    json_object_object_add(o,"blockers",blocks);
    Json *cancels=json_object_new_object(),*rejects=json_object_new_object();
    for(int k=0;k<OC_COUNT;k++){
        if(d->cancel_causes[k])puti(cancels,cause_keys[k],d->cancel_causes[k]);
        if(d->reject_causes[k])puti(rejects,cause_keys[k],d->reject_causes[k]);
    }
    json_object_object_add(o,"cancellation_reasons",cancels);json_object_object_add(o,"rejection_reasons",rejects);
    return o;
}
Json *search_diagnostics_json(const SearchDiagnostics *d){
    Json *o=json_object_new_object();puti(o,"requested",d->requested);
    puti(o,"insufficient_labels",d->insufficient_labels);puti(o,"evaluated",d->evaluated);
    puti(o,"invalid_replays",d->invalid);puti(o,"with_signals",d->with_signals);
    puti(o,"with_orders",d->with_orders);puti(o,"with_fills",d->with_fills);
    puti(o,"with_completed_trades",d->with_trades);puti(o,"profitable_replays",d->profitable);
    json_object_object_add(o,"funnel",funnel_json(&d->funnel,&d->execution,d->completed));
    return o;
}
