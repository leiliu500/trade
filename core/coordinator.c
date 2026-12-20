#include "desk.h"
#include <math.h>
#include <string.h>

// Reproducible, token-free exploration plus a small allocation to prior winners.
// The caller supplies only memory whose observations precede this batch.
void deterministic_plan(Time start,int pair,Json *memory,bool *selected){
    memset(selected,0,CANDIDATES*sizeof *selected);
    int count=0;
    // Reserve six experiments per new family, covering both horizons.
    for(int family=0;family<3;family++)for(int horizon=0;horizon<2;horizon++)for(int k=0;k<3;k++){
        int variant=(int)((start/1000+pair+k*2)%6);
        int id=LEGACY_CANDIDATES+family*12+horizon*6+variant;
        selected[id]=true;count++;
    }
    int memory_limit=count+12;
    for(size_t k=0;k<json_object_array_length(memory)&&count<memory_limit;k++){
        Json *r=json_object_array_get_idx(memory,k),*score=field(r,"training");
        if(!field(r,"candidate_id")||scalar(score,"net_usd")<=0) continue;
        int id=json_object_get_int(field(r,"candidate_id"));
        for(int delta=-1;delta<=1&&count<memory_limit;delta++){
            int j=id+delta;
            if(j>=0&&j<CANDIDATES&&!selected[j]){selected[j]=true;count++;}
        }
    }
    int seed=(int)((start/1000+pair*17)%CANDIDATES);
    for(int k=0;count<SEARCH_BUDGET&&k<CANDIDATES;k++){
        int id=(seed+37*k)%CANDIDATES;
        if(!selected[id]){selected[id]=true;count++;}
    }
}
bool extend_plan(Json *ids,bool *selected,int *count){
    if(!json_object_is_type(ids,json_type_array)||!json_object_array_length(ids)||
       json_object_array_length(ids)>24) return false;
    bool next[CANDIDATES];memcpy(next,selected,sizeof next);
    int total=*count;
    for(size_t k=0;k<json_object_array_length(ids);k++){
        Json *v=json_object_array_get_idx(ids,k);
        if(!json_object_is_type(v,json_type_int)) return false;
        int64_t id=json_object_get_int64(v);
        if(id<0||id>=CANDIDATES) return false;
        if(!next[id]){next[id]=true;total++;}
    }
    if(total>SEARCH_BUDGET||total==*count) return false;
    memcpy(selected,next,sizeof next);*count=total;return true;
}
Json *training_brief(const Frame *v,int n){
    Json *o=json_object_new_object();
    double cost=0,range=0,long_range=0;int eligible=0;
    for(int k=0;k<n;k++){
        cost+=v[k].cost;range+=v[k].range;long_range+=v[k].slow_range[1];eligible+=v[k].eligible;
    }
    puti(o,"rows",n);puti(o,"first_ms",n?v[0].now:0);puti(o,"through_ms",n?v[n-1].now:0);
    puti(o,"eligible_frames",eligible);putn(o,"mean_cost_bp",n?cost/n:0);
    putn(o,"mean_minute_range_bp",n?range/n:0);putn(o,"mean_15m_range_bp",n?long_range/n:0);
    return o;
}
// Both accounts see the same event-time books and features. Their balances,
// positions, margin, cooldowns, models and drawdown halts remain independent.
void sync_market(Desk *d,const Desk *source){
    d->now=source->now;d->connected=source->connected;d->online=source->online;
    for(int i=0;i<NPAIR;i++){
        Pair *p=&d->pairs[i];const Pair *src=&source->pairs[i];
        p->book=src->book;p->contract=src->contract;
        reference(d,i,src->ref);
        Signal *s=&p->s;const Signal *r=&src->s;
        s->started=r->started;s->last_trade=r->last_trade;s->current=r->current;
        s->current.model_id=0;s->current.prediction=s->current.threshold=0;
        s->current.usable=s->current.above_cost=false;
        s->range=r->range;s->flow=r->flow;s->depth=r->depth;
        s->impulse=r->impulse;s->response=r->response;s->hurdle=r->hurdle;
        memcpy(s->slow_range,r->slow_range,sizeof s->slow_range);
        memcpy(s->location,r->location,sizeof s->location);
        memcpy(s->deviation,r->deviation,sizeof s->deviation);
        memcpy(s->breakout,r->breakout,sizeof s->breakout);
        memcpy(s->slow_impulse,r->slow_impulse,sizeof s->slow_impulse);
        memcpy(s->slow_response,r->slow_response,sizeof s->slow_response);
        s->direction=s->baseline=0;
    }
    value_account(d);
}
void benchmark_step(Desk *d,const Desk *source,bool enabled){
    sync_market(d,source);
    for(int i=0;i<NPAIR;i++){
        Pair *p=&d->pairs[i];
        p->gate=enabled?"Awaiting validated model":"Research disabled";
        p->s.current.gate=p->gate;
        int blocker=!enabled?OP_DISABLED:!using_model(p,d->now)?OP_NO_MODEL:!ready(d,i)?OP_MARKET:-1;
        if(blocker<0){apply_model(d,i);blocker=p->s.current.blocker;}
        observe_opportunity(d,i,blocker,p->s.current.usable,p->s.current.above_cost,p->s.direction!=0);
        // Disable cancels entries; existing positions retain normal risk exits.
        manage_pair(d,i);
    }
}
void manual_step(Desk *d,const Desk *source){
    sync_market(d,source);
    for(int i=0;i<NPAIR;i++){
        Pair *p=&d->pairs[i];Position *x=&p->pos;
        p->gate="Awaiting manual instruction";
        p->s.current=(Reading){.at=d->now,.gross=NAN,.net=NAN,.gate=p->gate};
        p->s.direction=0;
        if(x->order&&!x->reduce){
            ManualQuote quote;
            if(manual_quote(d,i,x->order,x->order_usd,&quote)){
                p->s.direction=x->order;p->s.current.side=x->order;
                p->s.current.size=quote.units;p->s.current.cost=p->s.hurdle=quote.cost_bp;
                p->s.current.gate="Manual instruction";
            }else p->s.current.gate="Market data unavailable";
        }
        manage_pair(d,i);
    }
}
