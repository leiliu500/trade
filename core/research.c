#include "desk.h"
#include <math.h>
#include <string.h>

#define TERMS (2*FACTORS)
static const char *const names[FACTORS]={"flow","depth","impulse","efficiency","depletion",
    "impact","absorption","peer_gap","recovery","momentum_5m","efficiency_5m",
    "momentum_15m","efficiency_15m"};
static const char *const families[FAMILIES]={"microstructure","trend","breakout","mean_reversion"};
static const int horizons[HORIZONS]={30,90,180,300,900};
static double bounded(double x){return isfinite(x)?fmin(1,fmax(-1,x)):0;}
ActivityPolicy activity_policy(int hold){
    return hold>=900?(ActivityPolicy){4,2,2}:hold>=300?(ActivityPolicy){8,3,2}:(ActivityPolicy){12,4,4};
}
static bool activity_pass(Score s,int hold,bool training){
    ActivityPolicy p=activity_policy(hold);
    return s.valid&&s.trades>=(training?p.training_trades:p.test_trades)&&s.active_blocks>=p.quarters;
}
static bool beats(Score,Score,const Limits *,int);
bool training_qualified(const Study *s,const Limits *cfg){
    return s->model.hold_s&&s->labels>=300&&activity_pass(s->train,s->model.hold_s,true)&&s->train.net>cfg->deposit*s->train.drawdown/100;
}
static bool valid_horizon(int seconds){
    for(int h=0;h<HORIZONS;h++) if(seconds==horizons[h]) return true;
    return false;
}
static double model_range(const Frame *f,const Model *m){
    return m->hold_s>=900?f->slow_range[1]:m->hold_s>=300?f->slow_range[0]:f->range;
}
static bool same_contract(const Instrument *a,const Instrument *b){
    if(a->tick!=b->tick||a->lot!=b->lot||a->max_units!=b->max_units||
       a->multiplier!=b->multiplier||a->count!=b->count) return false;
    for(int k=0;k<a->count;k++) if(a->bands[k].usd!=b->bands[k].usd||
        a->bands[k].initial!=b->bands[k].initial||
        a->bands[k].maintenance!=b->bands[k].maintenance) return false;
    return true;
}

bool using_model(const Pair *p,Time now){
    const Study *s=&p->study;
    return s->approved&&s->tested>0&&now>s->tested&&now-s->tested<MODEL_TTL&&
        same_contract(&s->contract,&p->contract);
}
// Apply a new version only between positions. The research worker never
// writes into the live account, and can only supply bounded coefficients.
bool publish_study(Desk *d,int i,const Study *s){
    Pair *p=&d->pairs[i];
    if(!s->updated||s->updated<=p->study.updated||s->through>d->now) return false;
    bool change=s->tested!=p->study.tested;
    bool review=s->renewals>0&&s->origin_tested&&s->origin_tested==p->study.origin_tested&&
        !memcmp(&s->model,&p->study.model,sizeof s->model);
    if(change&&!review&&(p->pos.units||p->pos.order)) return false;
    if(s->approved){
        const Model *m=&s->model;
        if(!same_contract(&s->contract,&p->contract)||!s->validated||!s->tested||s->tested!=s->through||s->split>=s->tested||
           !training_qualified(s,&d->cfg)||
           !beats(s->test[0],s->baseline[0],&d->cfg,m->hold_s)||!beats(s->test[1],s->baseline[1],&d->cfg,m->hold_s)||
           !beats(s->stress[0],s->stress_baseline[0],&d->cfg,m->hold_s)||
           !beats(s->stress[1],s->stress_baseline[1],&d->cfg,m->hold_s)||
           d->now-s->tested>=MODEL_TTL||
           s->rows!=BATCH_ROWS||m->anchor< -1||m->anchor>=FACTORS||
           !valid_horizon(m->hold_s)||m->family<0||m->family>=FAMILIES||
           (m->family&&(m->anchor!=-1||m->hold_s<300))||
           !(m->buffer>=0&&m->buffer<=5&&m->stop_scale>=.5&&m->stop_scale<=1)) return false;
        for(int j=0;j<TERMS;j++) if(!isfinite(m->weight[j])) return false;
    }
    p->study=*s;
    if(change) report(d,i,s->approved?"Model adopted":"Model rejected",s->reason,0,0,0,0);
    return true;
}
static double stop_for(const Model *m,double range){
    return fmin(24,fmax(10,range*m->stop_scale));
}
void exit_limits(const Pair *p,Time now,double *stop,double *target,int *hold){
    *stop=24; *target=45; *hold=180;
    if(!using_model(p,now)) return;
    const Model *m=&p->study.model;
    double range=m->hold_s>=900?p->s.slow_range[1]:m->hold_s>=300?p->s.slow_range[0]:p->s.range;
    *stop=stop_for(m,range);
    *target=fmin(45,2*(*stop));
    *hold=m->hold_s;
}
// Only the current book and trailing features are visible to an entry.
bool capture_frame(const Desk *d,int i,Frame *f){
    const Pair *p=&d->pairs[i];
    const Signal *s=&p->s;
    const Reading *r=&s->current;
    if(!ready(d,i)||!s->started||d->now-s->started<60000||r->at!=d->now) return false;
    double mid=(p->book.bid[0].px+p->book.ask[0].px)*.5;
    double spread=10000*(p->book.ask[0].px-p->book.bid[0].px)/mid;
    *f=(Frame){.now=d->now,.end=p->ref.end,.book=p->book,.mark=p->ref.mark,
        .funding=p->ref.hourly_usd,.rate=p->ref.hourly_rate,.size=r->size,
        .cost=r->cost-fmax(0,r->side*p->ref.hourly_rate)*500,.range=s->range,
        .slow_range={s->slow_range[0],s->slow_range[1]},
        .location={s->location[0],s->location[1]},.deviation={s->deviation[0],s->deviation[1]},
        .breakout={s->breakout[0],s->breakout[1]},
        .market_eligible=spread<=3&&d->now-p->book.stamp<=500&&r->size>0&&isfinite(r->cost),
        .baseline=s->baseline,.eligible=isfinite(r->net)&&spread<=3&&
            s->last_trade&&d->now-s->last_trade<=1800&&d->now-p->book.stamp<=500,
        .x={bounded(s->flow),bounded(s->depth),bounded(s->impulse/fmax(1,s->range)),
            bounded(s->response),bounded(r->depletion),bounded(r->impact*mid/(10000*p->contract.tick)),
            bounded(r->absorption),bounded(r->lag/3),bounded(r->recovery),
            bounded(s->slow_impulse[0]/fmax(1,s->slow_range[0])),bounded(s->slow_response[0]),
            bounded(s->slow_impulse[1]/fmax(1,s->slow_range[1])),bounded(s->slow_response[1])}};
    return true;
}
static double forecast(const Model *m,const double *x){
    double y=0,scale=m->anchor<0?0:fabs(x[m->anchor]);
    for(int j=0;j<FACTORS;j++) y+=x[j]*(m->weight[j]+scale*m->weight[j+FACTORS]);
    return y;
}
// Offline compatibility for old nine-input frames. Only preceding sampled
// books are used; this is a sampled approximation of the live trailing window.
void restore_trailing_features(Frame *v,int k){
    Frame *f=&v[k];
    double mid=(f->book.bid[0].px+f->book.ask[0].px)*.5;
    for(int h=0;h<2;h++){
        Time target=f->now-(h?900000:300000);
        double high=mid,low=mid,last=mid,path=0;
        int first=k;
        bool continuous=true;
        while(first>0&&v[first].now>target){
            if(v[first].now-v[first-1].now>2500) continuous=false;
            first--;
            double px=(v[first].book.bid[0].px+v[first].book.ask[0].px)*.5;
            high=fmax(high,px);low=fmin(low,px);path+=fabs(last-px);last=px;
        }
        f->slow_range[h]=f->x[9+2*h]=f->x[10+2*h]=0;
        if(!continuous||v[first].now>target||target-v[first].now>1500) continue;
        f->slow_range[h]=10000*(high-low)/mid;
        f->x[9+2*h]=bounded(10000*(mid-last)/mid/fmax(1,f->slow_range[h]));
        f->x[10+2*h]=path>0?bounded((mid-last)/path):0;
    }
}
// New families use executable quote readiness and completed price windows.
// The legacy continuation forecast is not an input-readiness requirement.
static bool inputs(const Frame *f,const Model *m,double *x){
    if(!m->family){memcpy(x,f->x,FACTORS*sizeof *x);return f->eligible;}
    memset(x,0,FACTORS*sizeof *x);
    int h=m->hold_s>=900?1:0;
    if(!f->market_eligible)return false;
    x[0]=f->x[0];x[1]=f->x[1];
    x[2]=f->x[9+2*h];x[3]=f->x[10+2*h];
    if(m->family==2){x[4]=f->location[h];x[5]=f->breakout[h];}
    if(m->family==3){x[2]=-x[2];x[3]=-x[3];x[4]=-f->location[h];x[5]=-f->deviation[h];}
    return true;
}
static bool setup(const Frame *f,const Model *m,int side){
    int h=m->hold_s>=900?1:0;
    if(m->family==1)return side*f->x[9+2*h]>=.2&&side*f->x[10+2*h]>=.25;
    if(m->family==2)return side*f->breakout[h]>0&&side*f->x[9+2*h]>0;
    if(m->family==3)return -side*f->deviation[h]>=.2&&side*f->x[2]>0;
    return true;
}
static int decide(const Frame *f,const Model *m,Reading *r){
    double x[FACTORS];bool eligible=inputs(f,m,x);
    double y=forecast(m,x);
    int side=y>0?1:-1;
    double cost=f->cost+fmax(0,side*f->rate)*10000*m->hold_s/3600;
    double range=model_range(f,m);
    r->prediction=y;
    r->threshold=cost+m->buffer;
    r->usable=eligible&&f->size>0;
    r->above_cost=r->usable&&isfinite(y)&&fabs(y)>r->threshold;
    r->blocker=-1;
    if(!eligible||!f->size) {r->gate="Waiting for fresh flow";r->blocker=OP_FLOW;}
    else if(f->end-f->now<5000) {r->gate="Funding rollover";r->blocker=OP_FUNDING;}
    else if(!m->family&&side*f->x[6]>=.8) {r->gate="Aggressive flow absorbed";r->blocker=OP_ABSORPTION;}
    else if(m->hold_s>=300&&range<=0) {r->gate="Building horizon history";r->blocker=OP_HORIZON;}
    else if(range<cost||fmin(45,2*stop_for(m,range))<=cost) {r->gate="Range below costs";r->blocker=OP_RANGE;}
    else if(!isfinite(y)||fabs(y)<=r->threshold) {r->gate="Model below costs";r->blocker=OP_PREDICTION;}
    else if(!setup(f,m,side)){r->gate="Waiting for family setup";r->blocker=OP_SETUP;}
    else{
        r->gate=side>0?"Model long":"Model short";
        return side;
    }
    return 0;
}
void apply_model(Desk *d,int i){
    Pair *p=d->pairs+i;
    Frame f;
    p->s.direction=0;p->s.current.blocker=OP_HISTORY;
    p->s.current.usable=p->s.current.above_cost=false;
    if(!capture_frame(d,i,&f)) return;
    Reading *r=&p->s.current;
    r->model_id=p->study.tested;
    p->s.direction=decide(&f,&p->study.model,r);
    p->s.hurdle=r->threshold-p->study.model.buffer;
    p->gate=r->gate;
}

// Ridge fit of signed future midpoint movement in bp. Generate each
// interaction family x[j] * abs(x[anchor]) from the same causal inputs.
// With no intercept all predictions reverse under sign inversion.
static int fit(const Frame *v,int n,Model *m){
    int dim=m->anchor<0?FACTORS:TERMS;
    double a[TERMS][TERMS+1]={0};
    int labels=0,end=0,gap=-1;
    for(int k=0;k<n;k++){
        double features[FACTORS];
        if(!inputs(&v[k],m,features)||(m->hold_s>=300&&model_range(&v[k],m)<=0)) continue;
        Time target=v[k].now+m->hold_s*1000;
        while(end<n&&v[end].now<target){
            end++;
            if(end<n&&v[end].now-v[end-1].now>2500) gap=end;
        }
        if(end==n) break;
        if(gap>k||v[end].now-target>1500||v[end].now-v[end].book.stamp>500) continue;
        double y=10000*((v[end].book.bid[0].px+v[end].book.ask[0].px)/
                        (v[k].book.bid[0].px+v[k].book.ask[0].px)-1);
        double x[TERMS];
        for(int j=0;j<FACTORS;j++){
            x[j]=features[j];
            x[j+FACTORS]=m->anchor<0?0:x[j]*fabs(features[m->anchor]);
        }
        for(int j=0;j<dim;j++){
            for(int z=0;z<dim;z++) a[j][z]+=x[j]*x[z];
            a[j][dim]+=x[j]*fmax(-90,fmin(90,y));
        }
        labels++;
    }
    if(labels<60) return labels;
    // Positive diagonal regularization keeps every elimination pivot positive.
    for(int k=0;k<dim;k++) a[k][k]+=.02*labels;
    for(int k=0;k<dim;k++){
        double pivot=a[k][k];
        for(int z=k;z<=dim;z++) a[k][z]/=pivot;
        for(int j=0;j<dim;j++) if(j!=k){
            double ratio=a[j][k];
            for(int z=k;z<=dim;z++) a[j][z]-=ratio*a[k][z];
        }
    }
    for(int j=0;j<dim;j++) m->weight[j]=a[j][dim];
    return labels;
}

// Each simulation gets a separate empty account. Replay uses the production
// order, fee, funding, margin and exit code. No position crosses a fold.
static Score simulate(const Frame *v,int n,const Instrument *c,Limits cfg,const Model *m,double extra_cost){
    Desk d;
    reset(&d,cfg,v[0].now);
    d.connected=d.online=true;
    Pair *p=d.pairs;
    p->contract=*c;
    if(m) p->study=(Study){.approved=true,.tested=v[0].now-1,.model=*m,.contract=*c};
    bool valid=true;
    Score score={0};
    unsigned active=0;
    for(int k=0;k<n;k++){
        Frame adjusted=v[k];
        adjusted.cost+=extra_cost;
        const Frame *f=&adjusted;
        if(k&&f->now-v[k-1].now>2500){
            if(p->pos.units){valid=false;score.invalid_reason=REPLAY_GAP;break;}
            if(p->pos.order)report(&d,0,"Cancelled","Replay data gap",0,0,0,0);
            p->pos.order=0;
        }
        d.now=f->now;
        p->contract.received=f->now;
        p->book=f->book;
        reference(&d,0,(Reference){f->now,f->end,f->mark,f->funding,f->rate,0,false});
        value_account(&d);
        p->s.range=f->range;
        memcpy(p->s.slow_range,f->slow_range,sizeof p->s.slow_range);
        // Frozen research coefficients remain in force throughout a fold.
        // Live model expiry must not switch a four-hour replay to baseline exits.
        if(m) p->study.tested=f->now-1;
        Reading *r=&p->s.current;
        *r=(Reading){.size=f->size,.model_id=m?v[0].now-1:0};
        p->s.direction=m?decide(f,m,r):f->baseline;
        score.eligible+=m?r->usable:f->eligible;
        if(m&&r->usable&&(!strcmp(r->gate,"Range below costs")||!strcmp(r->gate,"Model below costs")))
            score.cost_blocked++;
        p->s.hurdle=m?r->threshold-m->buffer:f->cost+fmax(0,f->baseline*f->rate)*500;
        bool signal=p->s.direction!=0;
        int blocker=m?r->blocker:OP_FLOW;
        // Reserve a complete holding interval plus both order delays, even
        // if this particular trade would have hit its target sooner.
        if(!p->pos.units&&v[n-1].now-f->now<(m?m->hold_s:180)*1000+2*cfg.latency_ms+6000)
            {p->s.direction=0;if(signal)blocker=OP_END_WINDOW;}
        if(m)observe_opportunity(&d,0,blocker,r->usable,r->above_cost,signal);
        int closed=p->pos.roundtrips;
        manage_pair(&d,0);
        if(p->pos.roundtrips>closed)
            active|=1U<<(4*(f->now-v[0].now)/(v[n-1].now-v[0].now+1));
        if(d.halted||d.incomplete){valid=false;score.invalid_reason=d.incomplete?REPLAY_FUNDING:REPLAY_HALT;break;}
    }
    score.trades=p->pos.roundtrips;
    score.wins=p->pos.wins;
    score.net=d.equity-cfg.deposit;
    score.drawdown=d.worst_dd;
    score.valid=valid&&!p->pos.units&&isfinite(d.equity);
    if(!score.invalid_reason&&p->pos.units)score.invalid_reason=REPLAY_OPEN;
    if(!isfinite(d.equity))score.invalid_reason=REPLAY_NONFINITE;
    score.funnel=p->opportunities;score.execution=p->decisions;
    score.queued=(int)p->decisions.queued;
    score.cancelled=(int)p->decisions.cancelled;
    for(int j=0;j<4;j++) score.active_blocks+=(active>>j)&1U;
    return score;
}

static bool beats(Score test,Score baseline,const Limits *cfg,int hold){
    // Require an extra two basis points of profit per maximum-size trade.
    return activity_pass(test,hold,false)&&baseline.valid&&
        test.net>fmax(0,baseline.net)+test.trades*cfg->max_trade*.0002&&
        test.drawdown<cfg->halt_pct*.5;
}
void research(const Frame *v,int n,const Instrument *c,Limits cfg,Study *out){
    research_selected(v,n,c,cfg,NULL,out);
}
void research_selected(const Frame *v,int n,const Instrument *c,Limits cfg,const bool *selected,Study *out){
    research_diagnosed(v,n,c,cfg,selected,out,NULL);
}
void research_diagnosed(const Frame *v,int n,const Instrument *c,Limits cfg,const bool *selected,Study *out,ResearchAudit *audit){
    if(audit)memset(audit,0,sizeof *audit);
    *out=(Study){.rows=n,.reason="Collecting history",.contract=*c};
    if(n<=0||n>BATCH_ROWS) return;
    out->through=v[n-1].now;
    for(int k=0;k<n;k++){
        if((k&&v[k].now<=v[k-1].now)||v[k].book.stamp>v[k].now){
            out->reason="Invalid chronology";return;
        }
    }
    int train=n<TRAIN_ROWS?n:TRAIN_ROWS;
    if(train<300) return;
    out->fitted=train;
    out->split=v[train-1].now;
    double best=-INFINITY;
    double horizon_best[HORIZONS];
    for(int h=0;h<HORIZONS;h++) horizon_best[h]=-INFINITY;
    static const int buffers[]={0,2,5};
    for(int h=0;h<HORIZONS;h++) for(int group=0;group<FACTORS+1+(h>=3?3:0);group++){
        int family=group>FACTORS?group-FACTORS:0;
        int anchor=family?-1:group-1;
        int first=family?LEGACY_CANDIDATES+(family-1)*12+(h-3)*6:(h*(FACTORS+1)+group)*6;
        bool requested=!selected;
        for(int k=0;selected&&k<6;k++) requested|=selected[first+k];
        if(!requested) continue;
        Model candidate={.anchor=anchor,.hold_s=horizons[h],.family=family};
        int labels=fit(v,train,&candidate);
        for(int j=0;j<3;j++) for(int z=0;z<2;z++){
            int id=first+j*2+z;
            if(selected&&!selected[id]) continue;
            CandidateAudit item={.id=id,.labels=labels,.evaluated=labels>=60};
            if(labels<60){
                search_observe(&out->search,&item);search_observe(&out->horizon_search[h],&item);search_observe(&out->family_search[family],&item);
                if(audit)audit->items[audit->count++]=item;
                continue;
            }
            candidate.buffer=buffers[j];
            candidate.stop_scale=z?1:.5;
            out->candidates++;
            out->horizon_candidates[h]++;
            Score score=simulate(v,train,c,cfg,&candidate,0);
            item.score=score;
            search_observe(&out->search,&item);search_observe(&out->horizon_search[h],&item);search_observe(&out->family_search[family],&item);
            if(audit)audit->items[audit->count++]=item;
            if(!score.valid){out->horizon_invalid[h]++;continue;}
            double objective=score.net-cfg.deposit*score.drawdown/100;
            bool activity=activity_pass(score,candidate.hold_s,true);
            bool previous=activity_pass(out->train,out->model.hold_s,true);
            bool horizon_activity=activity_pass(out->horizon[h],horizons[h],true);
            if(horizon_best[h]==-INFINITY||(activity==horizon_activity?objective>horizon_best[h]:activity)){
                horizon_best[h]=objective;
                out->horizon[h]=score;
            }
            if(!out->model.hold_s||(activity==previous?objective>best:activity)){
                best=objective;
                out->objective=objective;
                out->candidate_id=id;
                out->model=candidate;
                out->train=score;
                out->labels=labels;
            }
        }
    }
    out->reason=train<TRAIN_ROWS?"Training preview":training_qualified(out,&cfg)?
        "Awaiting unseen data":"Training activity or profit failed";
    if(n==BATCH_ROWS) validate_model(v,c,cfg,out);
}
void validate_model(const Frame *v,const Instrument *c,Limits cfg,Study *out){
    if(out->fitted!=TRAIN_ROWS||out->split!=v[TRAIN_ROWS-1].now||out->tested) return;
    out->rows=BATCH_ROWS;
    out->through=v[BATCH_ROWS-1].now;
    out->tested=out->origin_tested=out->through;
    if(out->through-v[0].now>BATCH_ROWS*1250LL){
        out->reason="Insufficient feed coverage";return;
    }
    if(!training_qualified(out,&cfg)){
        out->reason="Insufficient training evidence";return;
    }
    // Only the single training winner can see these two disjoint blocks.
    out->validated=true;
    bool pass=true;
    for(int j=0;j<2;j++){
        const Frame *test=v+TRAIN_ROWS+j*TEST_ROWS;
        out->test_first[j]=test[0].now;out->test_last[j]=test[TEST_ROWS-1].now;
        out->test[j]=simulate(test,TEST_ROWS,c,cfg,&out->model,0);
        out->baseline[j]=simulate(test,TEST_ROWS,c,cfg,NULL,0);
        pass=beats(out->test[j],out->baseline[j],&cfg,out->model.hold_s)&&pass;
        Limits stressed=cfg;
        stressed.slip_bp+=1;
        if(stressed.latency_ms<250) stressed.latency_ms=250;
        out->stress[j]=simulate(test,TEST_ROWS,c,stressed,&out->model,2);
        out->stress_baseline[j]=simulate(test,TEST_ROWS,c,stressed,NULL,2);
        pass=beats(out->stress[j],out->stress_baseline[j],&cfg,out->model.hold_s)&&pass;
    }
    out->approved=pass;
    out->reason=pass?"Passed activity, profit and stress":"Failed unseen activity, profit or stress";
}

// Revalidate unchanged coefficients against the next non-overlapping forward
// block. Passing extends only the evidence timestamp, never the three-hour TTL.
bool renew_model(const Frame *v,int n,Limits cfg,Study *s){
    if(n!=TEST_ROWS||!s->approved||!s->validated||!training_qualified(s,&cfg)||v[0].now<=s->tested)return false;
    for(int k=0;k<n;k++)if((k&&v[k].now<=v[k-1].now)||v[k].book.stamp>v[k].now)return false;
    Score normal=simulate(v,n,&s->contract,cfg,&s->model,0);
    Score baseline=simulate(v,n,&s->contract,cfg,NULL,0);
    Limits stressed=cfg;stressed.slip_bp+=1;if(stressed.latency_ms<250)stressed.latency_ms=250;
    Score stress=simulate(v,n,&s->contract,stressed,&s->model,2);
    Score stress_baseline=simulate(v,n,&s->contract,stressed,NULL,2);
    bool coverage=v[n-1].now-v[0].now<=TEST_ROWS*1250LL;
    bool pass=coverage&&beats(normal,baseline,&cfg,s->model.hold_s)&&beats(stress,stress_baseline,&cfg,s->model.hold_s);
    if(!s->origin_tested)s->origin_tested=s->tested;
    s->test[0]=s->test[1];s->baseline[0]=s->baseline[1];
    s->stress[0]=s->stress[1];s->stress_baseline[0]=s->stress_baseline[1];
    s->test_first[0]=s->test_first[1];s->test_last[0]=s->test_last[1];
    s->test[1]=normal;s->baseline[1]=baseline;s->stress[1]=stress;s->stress_baseline[1]=stress_baseline;
    s->test_first[1]=v[0].now;s->test_last[1]=v[n-1].now;
    s->tested=s->through=v[n-1].now;s->renewals++;s->approved=pass;
    s->reason=pass?"Passed forward activity, profit and stress":"Failed forward activity, profit or stress";
    return true;
}

static Json *score_json(Score s){
    Json *o=json_object_new_object();
    puti(o,"trades",s.trades); puti(o,"wins",s.wins);
    putn(o,"net_usd",s.net); putn(o,"drawdown_pct",s.drawdown); putb(o,"valid",s.valid);
    puti(o,"active_quarters",s.active_blocks);puti(o,"eligible_frames",s.eligible);
    puti(o,"cost_blocked_frames",s.cost_blocked);puti(o,"entries_queued",s.queued);
    puti(o,"entries_cancelled",s.cancelled);
    static const char *const invalid[]={"none","gap_while_exposed","risk_halt","incomplete_funding","open_position_at_end","nonfinite_equity"};
    putsj(o,"invalid_reason",invalid[s.invalid_reason>=0&&s.invalid_reason<=REPLAY_NONFINITE?s.invalid_reason:0]);
    json_object_object_add(o,"funnel",funnel_json(&s.funnel,&s.execution,s.trades));
    return o;
}
Json *research_audit_json(const ResearchAudit *audit){
    Json *a=json_object_new_array();
    for(int k=0;k<audit->count;k++){
        const CandidateAudit *c=&audit->items[k];
        Json *o=json_object_new_object();int anchor=(c->id%84)/6;
        int family=c->id<LEGACY_CANDIDATES?0:1+(c->id-LEGACY_CANDIDATES)/12;
        int h=family?3+(c->id-LEGACY_CANDIDATES)%12/6:c->id/84;
        puti(o,"candidate_id",c->id);puti(o,"hold_s",horizons[h]);
        putsj(o,"family",families[family]);
        putsj(o,"interaction",family?"linear":anchor?names[anchor-1]:"linear");
        static const int buffers[]={0,2,5};
        puti(o,"buffer_bp",buffers[(c->id%6)/2]);putn(o,"stop_scale",c->id%2?1:.5);
        puti(o,"labels",c->labels);putb(o,"evaluated",c->evaluated);
        putsj(o,"status",!c->evaluated?"insufficient_labels":c->score.valid?"evaluated":"invalid_replay");
        if(c->evaluated)json_object_object_add(o,"training",score_json(c->score));
        json_object_array_add(a,o);
    }
    return a;
}
Json *study_json(const Study *s){
    Json *o=json_object_new_object();
    puti(o,"version",5);puti(o,"qualification_version",QUALIFICATION_VERSION);puti(o,"diagnostics_version",1);
    json_object_object_add(o,"search",search_diagnostics_json(&s->search));
    puti(o,"updated",s->updated);puti(o,"through",s->through);
    puti(o,"split",s->split); puti(o,"tested",s->tested);
    puti(o,"rows",s->rows); puti(o,"required",BATCH_ROWS); puti(o,"training_rows",TRAIN_ROWS);
    puti(o,"test_rows",TEST_ROWS);
    puti(o,"fitted",s->fitted); puti(o,"labels",s->labels); puti(o,"candidates",s->candidates);
    if(s->model.hold_s) puti(o,"candidate_id",s->candidate_id);
    putb(o,"approved",s->approved);
    putb(o,"training_activity_pass",activity_pass(s->train,s->model.hold_s,true));
    putb(o,"training_profit_pass",s->train.valid&&s->objective>0);
    putn(o,"training_objective_usd",s->objective);
    ActivityPolicy policy=activity_policy(s->model.hold_s);
    puti(o,"minimum_training_trades",policy.training_trades);puti(o,"minimum_test_trades",policy.test_trades);
    puti(o,"required_active_quarters",policy.quarters);
    puti(o,"origin_tested",s->origin_tested);puti(o,"forward_reviews",s->renewals);
    puti(o,"model_ttl_ms",MODEL_TTL);puti(o,"forward_review_rows",TEST_ROWS);puti(o,"history_retention_days",7);
    Json *search=json_object_new_array();
    for(int h=0;h<HORIZONS;h++){
        Json *row=json_object_new_object();
        puti(row,"hold_s",horizons[h]);puti(row,"candidates",s->horizon_candidates[h]);
        ActivityPolicy hp=activity_policy(horizons[h]);
        puti(row,"minimum_training_trades",hp.training_trades);puti(row,"minimum_test_trades",hp.test_trades);
        puti(row,"required_active_quarters",hp.quarters);
        puti(row,"invalid_replays",s->horizon_invalid[h]);
        json_object_object_add(row,"training",score_json(s->horizon[h]));
        json_object_object_add(row,"search",search_diagnostics_json(&s->horizon_search[h]));
        json_object_array_add(search,row);
    }
    json_object_object_add(o,"horizons",search);
    Json *groups=json_object_new_array();
    for(int k=0;k<FAMILIES;k++){
        Json *g=search_diagnostics_json(&s->family_search[k]);putsj(g,"family",families[k]);
        json_object_array_add(groups,g);
    }
    json_object_object_add(o,"families",groups);
    putsj(o,"reason",s->reason?s->reason:"Collecting history");
    if(s->approved) puti(o,"expires",s->tested+MODEL_TTL);
    if(!s->model.hold_s) return o;
    const Model *m=&s->model;
    puti(o,"family_id",m->family);putsj(o,"family",families[m->family]);
    puti(o,"hold_s",m->hold_s);putn(o,"buffer_bp",m->buffer);putn(o,"stop_scale",m->stop_scale);
    puti(o,"anchor",m->anchor);
    Json *coefficients=json_object_new_array();
    for(int j=0;j<TERMS;j++)json_object_array_add(coefficients,json_object_new_double(m->weight[j]));
    json_object_object_add(o,"coefficients",coefficients);
    putsj(o,"interaction",m->anchor<0?"linear":names[m->anchor]);
    putsj(o,"coefficient_basis",m->family?"family-specific normalized price/flow features":"legacy microstructure inputs");
    Json *weights=json_object_new_object(),*terms=json_object_new_object();
    static const char *const basis[FACTORS]={"flow","depth","directional_momentum","directional_efficiency",
        "range_location","family_driver","unused_6","unused_7","unused_8","unused_9","unused_10","unused_11","unused_12"};
    for(int j=0;j<FACTORS;j++){
        const char *name=m->family?basis[j]:names[j];
        putn(weights,name,m->weight[j]);
        putn(terms,name,m->weight[j+FACTORS]);
    }
    json_object_object_add(o,"weights",weights);
    json_object_object_add(o,"interaction_weights",terms);
    json_object_object_add(o,"training",score_json(s->train));
    Json *blocks=json_object_new_array();
    if(s->validated){
        for(int j=0;j<2;j++){
            Json *v=json_object_new_object();
            puti(v,"first_ms",s->test_first[j]);puti(v,"last_ms",s->test_last[j]);
            json_object_object_add(v,"candidate",score_json(s->test[j]));
            json_object_object_add(v,"baseline",score_json(s->baseline[j]));
            json_object_object_add(v,"stressed_candidate",score_json(s->stress[j]));
            json_object_object_add(v,"stressed_baseline",score_json(s->stress_baseline[j]));
            json_object_array_add(blocks,v);
        }
    }
    json_object_object_add(o,"validation",blocks);
    return o;
}

// Persisted model recovery is versioned independently of the market features.
static bool read_int(Json *o,const char *key,int64_t low,int64_t high,int64_t *out){
    Json *v=field(o,key);
    if(!json_object_is_type(v,json_type_int))return false;
    int64_t n=json_object_get_int64(v);
    if(n<low||n>high)return false;
    *out=n;return true;
}
static bool read_score(Json *o,Score *s){
    int64_t n;
    *s=(Score){0};
    if(!json_object_is_type(field(o,"valid"),json_type_boolean))return false;
    s->valid=json_object_get_boolean(field(o,"valid"));
    if(!read_int(o,"trades",0,BATCH_ROWS,&n))return false;
    s->trades=(int)n;
    if(!read_int(o,"wins",0,s->trades,&n))return false;
    s->wins=(int)n;
    if(!read_int(o,"active_quarters",0,4,&n))return false;
    s->active_blocks=(int)n;
    s->net=scalar(o,"net_usd");s->drawdown=scalar(o,"drawdown_pct");
    return isfinite(s->net)&&isfinite(s->drawdown)&&s->drawdown>=0;
}
bool parse_study(Json *o,const Instrument *contract,Study *out){
    Study s={.contract=*contract};int64_t n;
    if(!read_int(o,"qualification_version",QUALIFICATION_VERSION,QUALIFICATION_VERSION,&n)||
       !read_int(o,"version",5,5,&n))return false;
    if(!read_int(o,"rows",BATCH_ROWS,BATCH_ROWS,&n))return false;
    s.rows=(int)n;
    if(!read_int(o,"fitted",TRAIN_ROWS,TRAIN_ROWS,&n))return false;
    s.fitted=(int)n;
    if(!read_int(o,"labels",300,TRAIN_ROWS,&n))return false;
    s.labels=(int)n;
    if(!read_int(o,"candidate_id",0,CANDIDATES-1,&n))return false;
    s.candidate_id=(int)n;
    if(!read_int(o,"candidates",1,CANDIDATES,&n))return false;
    s.candidates=(int)n;
    if(!read_int(o,"split",1,INT64_MAX-2,&s.split)||
       !read_int(o,"tested",s.split+1,INT64_MAX-1,&s.tested)||
       !read_int(o,"through",s.tested,s.tested,&s.through)||
       !read_int(o,"origin_tested",s.split+1,s.tested,&s.origin_tested)||
       !read_int(o,"updated",1,INT64_MAX,&s.updated))return false;
    if(!read_int(o,"forward_reviews",0,1000000,&n))return false;
    s.renewals=(int)n;
    if(!json_object_is_type(field(o,"approved"),json_type_boolean))return false;
    s.approved=json_object_get_boolean(field(o,"approved"));
    if(!read_int(o,"hold_s",30,900,&n)||!valid_horizon((int)n))return false;
    s.model.hold_s=(int)n;
    if(!read_int(o,"family_id",0,FAMILIES-1,&n))return false;
    s.model.family=(int)n;
    if(!read_int(o,"anchor",-1,FACTORS-1,&n))return false;
    s.model.anchor=(int)n;
    if(s.model.family&&(s.model.anchor!=-1||s.model.hold_s<300))return false;
    s.model.buffer=scalar(o,"buffer_bp");s.model.stop_scale=scalar(o,"stop_scale");
    if(!(s.model.buffer>=0&&s.model.buffer<=5&&s.model.stop_scale>=.5&&s.model.stop_scale<=1))return false;
    Json *a=field(o,"coefficients");
    if(!json_object_is_type(a,json_type_array)||json_object_array_length(a)!=TERMS)return false;
    for(int k=0;k<TERMS;k++){
        Json *v=json_object_array_get_idx(a,k);
        if(!json_object_is_type(v,json_type_double)&&!json_object_is_type(v,json_type_int))return false;
        s.model.weight[k]=json_object_get_double(v);if(!isfinite(s.model.weight[k]))return false;
    }
    if(!read_score(field(o,"training"),&s.train))return false;
    s.objective=scalar(o,"training_objective_usd");if(!isfinite(s.objective))return false;
    a=field(o,"validation");
    if(!json_object_is_type(a,json_type_array)||json_object_array_length(a)!=2)return false;
    for(int k=0;k<2;k++){
        Json *v=json_object_array_get_idx(a,k);
        if(!read_int(v,"first_ms",k?s.test_last[0]+1:s.split+1,s.tested,&s.test_first[k])||
           !read_int(v,"last_ms",s.test_first[k],s.tested,&s.test_last[k])||
           !read_score(field(v,"candidate"),&s.test[k])||!read_score(field(v,"baseline"),&s.baseline[k])||
           !read_score(field(v,"stressed_candidate"),&s.stress[k])||
           !read_score(field(v,"stressed_baseline"),&s.stress_baseline[k]))return false;
    }
    if(s.test_last[1]!=s.tested)return false;
    s.validated=true;s.reason=s.approved?"Restored approved model; forward review pending":"Restored failed forward review";
    *out=s;return true;
}

static Json *levels(const Level *l,int n){
    Json *a=json_object_new_array();
    for(int j=0;j<n;j++){
        json_object_array_add(a,json_object_new_double(l[j].px));
        json_object_array_add(a,json_object_new_double(l[j].units));
    }
    return a;
}
Json *frame_json(const Frame *f){
    Json *v=json_object_new_object(),*x=json_object_new_array();
    puti(v,"ms",f->now); puti(v,"end",f->end); puti(v,"stamp",f->book.stamp);
    putn(v,"mark",f->mark); putn(v,"funding",f->funding); putn(v,"rate",f->rate);
    putn(v,"size",f->size); putn(v,"cost",f->cost); putn(v,"range",f->range);
    putn(v,"range_5m",f->slow_range[0]);putn(v,"range_15m",f->slow_range[1]);
    puti(v,"baseline",f->baseline); putb(v,"eligible",f->eligible);
    putb(v,"market_eligible",f->market_eligible);
    for(int h=0;h<2;h++){
        putn(v,h?"location_15m":"location_5m",f->location[h]);
        putn(v,h?"deviation_15m":"deviation_5m",f->deviation[h]);
        putn(v,h?"breakout_15m":"breakout_5m",f->breakout[h]);
    }
    for(int j=0;j<FACTORS;j++) json_object_array_add(x,json_object_new_double(f->x[j]));
    json_object_object_add(v,"x",x);
    json_object_object_add(v,"bid",levels(f->book.bid,f->book.nb));
    json_object_object_add(v,"ask",levels(f->book.ask,f->book.na));
    return v;
}
static double num_at(Json *a,int j){
    Json *n=json_object_array_get_idx(a,j);
    return json_object_is_type(n,json_type_double)||json_object_is_type(n,json_type_int)?
        json_object_get_double(n):NAN;
}
static int parse_levels(Json *a,Level *l,int dir){
    if(!json_object_is_type(a,json_type_array)) return 0;
    size_t n=json_object_array_length(a);
    if(n>2*DEPTH||n%2) return 0;
    for(int j=0;j<(int)n/2;j++){
        l[j]=(Level){num_at(a,2*j),num_at(a,2*j+1)};
        if(!(l[j].px>0&&l[j].px<=1e8&&l[j].units>0&&l[j].units<=1e7)||
           (j&&dir*(l[j].px-l[j-1].px)<=0)) return 0;
    }
    return (int)n/2;
}
bool parse_frame(Json *v,Frame *f){
    if(!json_object_is_type(v,json_type_object)) return false;
    *f=(Frame){.now=json_object_get_int64(field(v,"ms")),.end=json_object_get_int64(field(v,"end")),
        .mark=scalar(v,"mark"),.funding=scalar(v,"funding"),.rate=scalar(v,"rate"),
        .size=scalar(v,"size"),.cost=scalar(v,"cost"),.range=scalar(v,"range"),
        .slow_range={field(v,"range_5m")?scalar(v,"range_5m"):0,
                     field(v,"range_15m")?scalar(v,"range_15m"):0},
        .baseline=json_object_get_int(field(v,"baseline")),.eligible=json_object_get_boolean(field(v,"eligible"))};
    f->market_eligible=json_object_get_boolean(field(v,"market_eligible"));
    const char *features[3][2]={{"location_5m","location_15m"},{"deviation_5m","deviation_15m"},{"breakout_5m","breakout_15m"}};
    double *values[]={f->location,f->deviation,f->breakout};
    for(int j=0;j<3;j++)for(int h=0;h<2;h++){
        values[j][h]=field(v,features[j][h])?scalar(v,features[j][h]):0;
        if(!isfinite(values[j][h])||fabs(values[j][h])>1||(f->market_eligible&&!field(v,features[j][h])))return false;
    }
    if(field(v,"market_eligible")&&!json_object_is_type(field(v,"market_eligible"),json_type_boolean))return false;
    Depth *b=&f->book;
    b->stamp=json_object_get_int64(field(v,"stamp"));
    b->nb=parse_levels(field(v,"bid"),b->bid,-1);
    b->na=parse_levels(field(v,"ask"),b->ask,1);
    b->synced=true;
    Json *x=field(v,"x");
    if(!json_object_is_type(x,json_type_array)) return false;
    int factors=(int)json_object_array_length(x);
    if(factors!=FACTORS&&factors!=9) return false;
    for(int j=0;j<factors;j++){
        f->x[j]=num_at(x,j);
        if(!(fabs(f->x[j])<=1)) return false;
    }
    return b->na&&b->nb&&b->ask[0].px>b->bid[0].px&&b->stamp>0&&b->stamp<=f->now&&
        f->now-b->stamp<=MAX_AGE&&f->end>f->now&&f->end-f->now<=HOUR&&
        f->mark>0&&f->mark<=1e8&&fabs(f->rate)<=.01&&fabs(f->funding)<=.02*f->mark&&
        isfinite(f->cost+f->size+f->range)&&f->cost>=0&&f->size>=0&&f->range>=0&&
        isfinite(f->slow_range[0]+f->slow_range[1])&&f->slow_range[0]>=0&&f->slow_range[1]>=0&&
        f->baseline>=-1&&f->baseline<=1&&json_object_is_type(field(v,"eligible"),json_type_boolean);
}
