#include "desk.h"
#include <math.h>
#include <string.h>

#define TERMS (2*FACTORS)
#define MODEL_TTL (3*HOUR)
static const char *const names[FACTORS]={"flow","depth","impulse","efficiency","depletion",
    "impact","absorption","peer_gap","recovery"};
static double bounded(double x){return isfinite(x)?fmin(1,fmax(-1,x)):0;}
static bool beats(Score,Score,const Limits *);

bool using_model(const Pair *p,Time now){
    const Study *s=&p->study;
    return s->approved&&s->tested>0&&now>s->tested&&now-s->tested<MODEL_TTL;
}
// Apply a new version only between positions. The research worker never
// writes into the live account, and can only supply bounded coefficients.
bool publish_study(Desk *d,int i,const Study *s){
    Pair *p=&d->pairs[i];
    if(!s->updated||s->updated<=p->study.updated||s->through>d->now) return false;
    bool change=s->tested!=p->study.tested;
    if(change&&(p->pos.units||p->pos.order)) return false;
    if(s->approved){
        const Model *m=&s->model;
        if(!s->validated||!s->tested||s->tested!=s->through||s->split>=s->tested||
           !s->train.valid||s->train.trades<12||s->labels<300||
           !beats(s->test[0],s->baseline[0],&d->cfg)||!beats(s->test[1],s->baseline[1],&d->cfg)||
           d->now-s->tested>=MODEL_TTL||
           s->rows!=BATCH_ROWS||m->anchor< -1||m->anchor>=FACTORS||
           (m->hold_s!=30&&m->hold_s!=90&&m->hold_s!=180)||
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
    *stop=stop_for(m,p->s.range);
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
        .baseline=s->baseline,.eligible=isfinite(r->net)&&spread<=3&&
            s->last_trade&&d->now-s->last_trade<=1800&&d->now-p->book.stamp<=500,
        .x={bounded(s->flow),bounded(s->depth),bounded(s->impulse/fmax(1,s->range)),
            bounded(s->response),bounded(r->depletion),bounded(r->impact*mid/(10000*p->contract.tick)),
            bounded(r->absorption),bounded(r->lag/3),bounded(r->recovery)}};
    return true;
}
static double forecast(const Model *m,const double *x){
    double y=0,scale=m->anchor<0?0:fabs(x[m->anchor]);
    for(int j=0;j<FACTORS;j++) y+=x[j]*(m->weight[j]+scale*m->weight[j+FACTORS]);
    return y;
}
static int decide(const Frame *f,const Model *m,Reading *r){
    double y=forecast(m,f->x);
    int side=y>0?1:-1;
    double cost=f->cost+fmax(0,side*f->rate)*10000*m->hold_s/3600;
    r->prediction=y;
    r->threshold=cost+m->buffer;
    if(!f->eligible||!f->size) r->gate="Waiting for fresh flow";
    else if(f->end-f->now<5000) r->gate="Funding rollover";
    else if(side*f->x[6]>=.8) r->gate="Aggressive flow absorbed";
    else if(f->range<cost||fmin(45,2*stop_for(m,f->range))<=cost) r->gate="Range below costs";
    else if(!isfinite(y)||fabs(y)<=r->threshold) r->gate="Model below costs";
    else{
        r->gate=side>0?"Model long":"Model short";
        return side;
    }
    return 0;
}
void apply_model(Desk *d,int i){
    Pair *p=d->pairs+i;
    Frame f;
    p->s.direction=0;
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
        if(!v[k].eligible) continue;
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
            x[j]=v[k].x[j];
            x[j+FACTORS]=m->anchor<0?0:x[j]*fabs(v[k].x[m->anchor]);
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
static Score simulate(const Frame *v,int n,const Instrument *c,Limits cfg,const Model *m){
    Desk d;
    reset(&d,cfg,v[0].now);
    d.connected=d.online=true;
    Pair *p=d.pairs;
    p->contract=*c;
    if(m) p->study=(Study){.approved=true,.tested=v[0].now-1,.model=*m};
    bool valid=true;
    for(int k=0;k<n;k++){
        const Frame *f=&v[k];
        if(k&&f->now-v[k-1].now>2500){
            if(p->pos.units){valid=false;break;}
            p->pos.order=0;
        }
        d.now=f->now;
        p->contract.received=f->now;
        p->book=f->book;
        reference(&d,0,(Reference){f->now,f->end,f->mark,f->funding,f->rate,0,false});
        value_account(&d);
        p->s.range=f->range;
        Reading *r=&p->s.current;
        *r=(Reading){.size=f->size,.model_id=m?p->study.tested:0};
        p->s.direction=m?decide(f,m,r):f->baseline;
        p->s.hurdle=m?r->threshold-m->buffer:f->cost+fmax(0,f->baseline*f->rate)*500;
        // Reserve a complete holding interval plus both order delays, even
        // if this particular trade would have hit its target sooner.
        if(!p->pos.units&&v[n-1].now-f->now<(m?m->hold_s:180)*1000+2*cfg.latency_ms+6000)
            p->s.direction=0;
        manage_pair(&d,0);
        if(d.halted||d.incomplete){valid=false;break;}
    }
    return (Score){p->pos.roundtrips,p->pos.wins,d.equity-cfg.deposit,d.worst_dd,
                   valid&&!p->pos.units&&isfinite(d.equity)};
}

static bool beats(Score test,Score baseline,const Limits *cfg){
    // Require an extra two basis points of profit per maximum-size trade.
    return test.valid&&baseline.valid&&test.trades>=4&&
        test.net>fmax(0,baseline.net)+test.trades*cfg->max_trade*.0002&&
        test.drawdown<cfg->halt_pct*.5;
}
void research(const Frame *v,int n,const Instrument *c,Limits cfg,Study *out){
    *out=(Study){.rows=n,.reason="Collecting history"};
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
    static const int horizons[]={30,90,180},buffers[]={0,2,5};
    for(int h=0;h<3;h++) for(int anchor=-1;anchor<FACTORS;anchor++){
        Model candidate={.anchor=anchor,.hold_s=horizons[h]};
        int labels=fit(v,train,&candidate);
        if(labels<60) continue;
        for(int j=0;j<3;j++) for(int z=0;z<2;z++){
            candidate.buffer=buffers[j];
            candidate.stop_scale=z?1:.5;
            out->candidates++;
            Score score=simulate(v,train,c,cfg,&candidate);
            if(!score.valid) continue;
            double objective=score.net-cfg.deposit*score.drawdown/100;
            if(!out->model.hold_s||((score.trades>=12)==(out->train.trades>=12)?
                objective>best:score.trades>=12)){
                best=objective;
                out->model=candidate;
                out->train=score;
                out->labels=labels;
            }
        }
    }
    out->reason=train<TRAIN_ROWS?"Training preview":"Awaiting unseen data";
    if(n==BATCH_ROWS) validate_model(v,c,cfg,out);
}
void validate_model(const Frame *v,const Instrument *c,Limits cfg,Study *out){
    if(out->fitted!=TRAIN_ROWS||out->split!=v[TRAIN_ROWS-1].now||out->tested) return;
    out->rows=BATCH_ROWS;
    out->through=v[BATCH_ROWS-1].now;
    out->tested=out->through;
    if(out->through-v[0].now>BATCH_ROWS*1250LL){
        out->reason="Insufficient feed coverage";return;
    }
    if(!out->model.hold_s||out->labels<300||out->train.trades<12||
       out->train.net<=cfg.deposit*out->train.drawdown/100){
        out->reason="Insufficient training evidence";return;
    }
    // Only the single training winner can see these two disjoint blocks.
    out->validated=true;
    bool pass=true;
    for(int j=0;j<2;j++){
        const Frame *test=v+TRAIN_ROWS+j*TEST_ROWS;
        out->test[j]=simulate(test,TEST_ROWS,c,cfg,&out->model);
        out->baseline[j]=simulate(test,TEST_ROWS,c,cfg,NULL);
        pass=beats(out->test[j],out->baseline[j],&cfg)&&pass;
    }
    out->approved=pass;
    out->reason=pass?"Passed both unseen blocks":"Failed unseen comparison";
}

static Json *score_json(Score s){
    Json *o=json_object_new_object();
    puti(o,"trades",s.trades); puti(o,"wins",s.wins);
    putn(o,"net_usd",s.net); putn(o,"drawdown_pct",s.drawdown); putb(o,"valid",s.valid);
    return o;
}
Json *study_json(const Study *s){
    Json *o=json_object_new_object();
    puti(o,"updated",s->updated);puti(o,"through",s->through);
    puti(o,"split",s->split); puti(o,"tested",s->tested);
    puti(o,"rows",s->rows); puti(o,"required",BATCH_ROWS); puti(o,"training_rows",TRAIN_ROWS);
    puti(o,"fitted",s->fitted); puti(o,"labels",s->labels); puti(o,"candidates",s->candidates);
    putb(o,"approved",s->approved);
    putsj(o,"reason",s->reason?s->reason:"Collecting history");
    if(s->approved) puti(o,"expires",s->tested+MODEL_TTL);
    if(!s->model.hold_s) return o;
    const Model *m=&s->model;
    puti(o,"hold_s",m->hold_s);putn(o,"buffer_bp",m->buffer);putn(o,"stop_scale",m->stop_scale);
    putsj(o,"interaction",m->anchor<0?"linear":names[m->anchor]);
    Json *weights=json_object_new_object(),*terms=json_object_new_object();
    for(int j=0;j<FACTORS;j++){
        putn(weights,names[j],m->weight[j]);
        putn(terms,names[j],m->weight[j+FACTORS]);
    }
    json_object_object_add(o,"weights",weights);
    json_object_object_add(o,"interaction_weights",terms);
    json_object_object_add(o,"training",score_json(s->train));
    Json *blocks=json_object_new_array();
    if(s->validated){
        for(int j=0;j<2;j++){
            Json *v=json_object_new_object();
            json_object_object_add(v,"candidate",score_json(s->test[j]));
            json_object_object_add(v,"baseline",score_json(s->baseline[j]));
            json_object_array_add(blocks,v);
        }
    }
    json_object_object_add(o,"validation",blocks);
    return o;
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
    puti(v,"baseline",f->baseline); putb(v,"eligible",f->eligible);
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
        .baseline=json_object_get_int(field(v,"baseline")),.eligible=json_object_get_boolean(field(v,"eligible"))};
    Depth *b=&f->book;
    b->stamp=json_object_get_int64(field(v,"stamp"));
    b->nb=parse_levels(field(v,"bid"),b->bid,-1);
    b->na=parse_levels(field(v,"ask"),b->ask,1);
    b->synced=true;
    Json *x=field(v,"x");
    if(!json_object_is_type(x,json_type_array)||json_object_array_length(x)!=FACTORS) return false;
    for(int j=0;j<FACTORS;j++){
        f->x[j]=num_at(x,j);
        if(!(fabs(f->x[j])<=1)) return false;
    }
    return b->na&&b->nb&&b->ask[0].px>b->bid[0].px&&b->stamp>0&&b->stamp<=f->now&&
        f->now-b->stamp<=MAX_AGE&&f->end>f->now&&f->end-f->now<=HOUR&&
        f->mark>0&&f->mark<=1e8&&fabs(f->rate)<=.01&&fabs(f->funding)<=.02*f->mark&&
        isfinite(f->cost+f->size+f->range)&&f->cost>=0&&f->size>=0&&f->range>=0&&
        f->baseline>=-1&&f->baseline<=1&&json_object_is_type(field(v,"eligible"),json_type_boolean);
}
