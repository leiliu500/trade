#include "desk.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

Limits defaults(void) {
    return (Limits){.deposit=10000,.max_trade=1000,.leverage=2,.fee_bp=5,.slip_bp=1,
        .risk_pct=.2,.halt_pct=3,.latency_ms=120};
}
void reset(Desk *d,Limits limits,Time start){
    memset(d,0,sizeof *d);
    d->now=d->start=start;
    d->cfg=limits;
    d->wallet=d->balance=d->equity=d->high=limits.deposit;
    for(int i=0;i<NPAIR;i++) d->pairs[i].gate="Awaiting market";
}
void report(Desk *d,int i,const char *kind,const char *note,double units,double px,double fee,double pnl) {
    if(i>=0&&i<NPAIR){
        Decisions *v=&d->pairs[i].decisions;
        if(!strcmp(kind,"Long queued")||!strcmp(kind,"Short queued")) v->queued++;
        else if(!strcmp(kind,"Cancelled")&&!d->pairs[i].pos.reduce){v->cancelled++;v->cancel_causes[order_cause(note)]++;}
        else if(!strcmp(kind,"Rejected")){v->rejected++;v->reject_causes[order_cause(note)]++;}
        else if(!strcmp(kind,"Open long")||!strcmp(kind,"Open short")) v->entry_fills++;
        else if(!strcmp(kind,"Close long")||!strcmp(kind,"Close short")) v->exit_fills++;
    }
    Entry e={.id=++d->seq,.at=d->now,.pair=i,.units=units,.price=px,.fee=fee,.pnl=pnl};
    if(i>=0&&i<NPAIR)snprintf(e.request_id,sizeof e.request_id,"%s",d->pairs[i].pos.request_id);
    snprintf(e.kind,sizeof e.kind,"%s",kind);
    snprintf(e.note,sizeof e.note,"%s",note);
    d->events[(e.id-1)%AUDIT]=e;
}
static void block(Desk *d,const char *reason) {
    if(!d->halted) report(d,-1,"Risk halt",reason,0,0,0,0);
    d->halted=true;
    for(int i=0;i<NPAIR;i++) if(!d->pairs[i].pos.reduce){
        if(d->pairs[i].pos.order)report(d,i,"Cancelled","Risk halt",0,0,0,0);
        d->pairs[i].pos.order=0;
    }
}
void disconnect_feed(Desk *d) {
    d->connected=d->online=false;
    for(int i=0;i<NPAIR;i++){
        Pair *p=d->pairs+i;
        p->book.synced=false;
        p->gate="Disconnected";
        if(p->pos.order) report(d,i,"Cancelled","Lost market connection",0,0,0,0);
        p->pos.order=0;
        p->pos.reduce=false;
        reset_signal(&p->s);
    }
}
static void settle(Desk *d,int i) {
    Position *x=&d->pairs[i].pos;
    if(x->accrued==0) return;
    d->wallet+=x->accrued;
    x->net+=x->accrued;
    x->trade_net+=x->accrued;
    report(d,i,"Funding","USD transfer",x->units,0,0,x->accrued);
    x->accrued=0;
}
// Accrue only the hourly rate that covers the interval. An update arriving
// shortly after the hour supplies the rate starting exactly at the boundary.
static void accrue(Desk *d,int i) {
    Pair *p=d->pairs+i;
    Position *x=&p->pos;
    if(!x->units) return;
    Time end=p->ref.end, from=end-HOUR;
    if(x->funded_to<from){
        x->missing_ms+=from-x->funded_to;
        x->funded_to=from;
        d->incomplete=true;
        block(d,"Missing funding period");
    }
    Time to=d->now<end?d->now:end;
    if(to>x->funded_to){
        double delta=-x->units*p->ref.hourly_usd*(to-x->funded_to)/HOUR;
        x->accrued+=delta; x->funding+=delta; x->funded_to=to;
        if(to==end) settle(d,i);
    }
}
void reference(Desk *d,int i,Reference r) {
    Pair *p=d->pairs+i;
    if(r.stamp<p->ref.stamp||r.end<p->ref.end) return;
    accrue(d,i);
    p->ref=r;
    accrue(d,i);
}
static bool book_valid(const Desk *d,const Pair *p) {
    return d->connected&&d->online&&p->book.synced&&p->book.nb&&p->book.na&&
        d->now>=p->book.stamp&&d->now-p->book.stamp<=MAX_AGE&&p->contract.received&&
        p->contract.enabled&&!p->ref.suspended;
}
bool ready(const Desk *d,int i) {
    const Pair *p=d->pairs+i;
    return book_valid(d,p)&&d->now-p->contract.received<SPEC_TTL&&
        p->ref.stamp>0&&d->now>=p->ref.stamp&&d->now-p->ref.stamp<=MAX_AGE&&d->now<p->ref.end;
}
static double rounded(double v,int side,const Instrument *c) {
    return side*ceil(side*v/c->tick-1e-9)*c->tick;
}
// Walk the visible 10 levels. Maximum participation is 10% of cumulative
// size. Round aggregate quantity to whole lots, and slippage against us.
double execution(const Pair *p,int side,double want,double slip,double *filled) {
    const Level *levels=side>0?p->book.ask:p->book.bid;
    int n=side>0?p->book.na:p->book.nb;
    double lot=p->contract.lot,available=0;
    for(int j=0;j<n;j++) available+=levels[j].units*.10;
    *filled=floor(fmin(available,want)/lot+1e-8)*lot;
    if(*filled<=0) return 0;
    double left=*filled,total=0;
    for(int j=0;j<n&&left>0;j++){
        double amount=fmin(left,levels[j].units*.10);
        total+=amount*rounded(levels[j].px*(1+side*slip/10000),side,&p->contract);
        left-=amount;
    }
    return total/ *filled;
}
double exit_value(const Desk *d,int i) {
    const Pair *p=d->pairs+i;
    const Position *x=&p->pos;
    if(!x->units) return 0;
    int side=x->units>0?-1:1;
    double got,qty=fabs(x->units);
    double px=execution(p,side,qty,d->cfg.slip_bp,&got);
    if(got<qty){
        double tail=side>0?p->book.ask[p->book.na-1].px:p->book.bid[p->book.nb-1].px;
        px=(px*got+rounded(tail*(1+side*d->cfg.slip_bp/10000),side,&p->contract)*(qty-got))/qty;
    }
    return x->units*(px-x->basis)-qty*px*d->cfg.fee_bp/10000+x->accrued;
}
static Band band(const Instrument *c,double notional) {
    int n=0;
    while(n+1<c->count&&notional>=c->bands[n+1].usd) n++;
    return c->bands[n];
}
void value_account(Desk *d) {
    d->balance=d->equity=d->wallet;
    d->exposure=d->initial=d->maintenance=0;
    bool current=true;
    for(int i=0;i<NPAIR;i++){
        Pair *p=d->pairs+i;
        Position *x=&p->pos;
        double notional=fabs(x->units)*p->ref.mark;
        Band b=band(&p->contract,notional);
        x->initial=fmax(1/d->cfg.leverage,b.initial)*notional;
        x->maintenance=b.maintenance*notional;
        d->initial+=x->initial;
        d->maintenance+=x->maintenance;
        d->exposure+=notional;
        d->balance+=x->units*(p->ref.mark-x->basis)+x->accrued;
        d->equity+=exit_value(d,i);
        if(x->units&&d->now-p->ref.stamp>MAX_AGE) current=false;
    }
    d->high=fmax(d->high,d->equity);
    d->worst_dd=fmax(d->worst_dd,100*(1-d->equity/d->high));
    if(current&&d->exposure>0&&d->balance<=d->maintenance&&!d->liquidating){
        d->liquidations++;
        d->liquidating=true;
        report(d,-1,"Liquidation","Maintenance margin breach",0,0,0,0);
        block(d,"Closing all positions");
    }
    if(d->exposure==0) d->liquidating=false;
    if(d->worst_dd>=d->cfg.halt_pct) block(d,"Drawdown limit");
}

static void submit(Desk *d,int i,int side,bool reduce,const char *reason){
    Position *x=&d->pairs[i].pos;
    x->order=side; x->reduce=reduce; x->sent=d->now;
    snprintf(x->reason,sizeof x->reason,"%s",reason);
    report(d,i,reduce?"Exit queued":side>0?"Long queued":"Short queued",reason,0,0,0,0);
    if(!reduce){
        x->model_id=d->pairs[i].s.current.model_id;
        d->events[(d->seq-1)%AUDIT].signal=d->pairs[i].s.current;
    }
}
static bool margins_current(Desk *d) {
    for(int i=0;i<NPAIR;i++) if(d->pairs[i].pos.units&&!ready(d,i)) return false;
    return true;
}
bool manual_quote(const Desk *d,int i,int side,double usd,ManualQuote *q){
    *q=(ManualQuote){0};
    if(i<0||i>=NPAIR||(side!=1&&side!=-1)||!isfinite(usd)||usd<=0||usd>d->cfg.max_trade||!ready(d,i))return false;
    const Pair *p=&d->pairs[i];
    double mid=(p->book.ask[0].px+p->book.bid[0].px)/2;
    if(mid<=0||10000*(p->book.ask[0].px-p->book.bid[0].px)/mid>3)return false;
    double worst=side>0?p->book.ask[p->book.na-1].px:p->book.bid[0].px;
    double want=usd/fmax(p->ref.mark,worst*(1+d->cfg.slip_bp/10000)+p->contract.tick);
    want=fmin(want,p->contract.max_units);
    double filled,closed;
    double entry=execution(p,side,want,d->cfg.slip_bp,&filled);
    double exit=execution(p,-side,filled,d->cfg.slip_bp,&closed);
    if(filled<=0||closed<filled||entry<=0||exit<=0)return false;
    q->units=filled;q->entry=entry;q->exit=exit;q->entry_fee=filled*entry*d->cfg.fee_bp/10000;
    q->roundtrip_usd=side*filled*(entry-exit)+filled*(entry+exit)*d->cfg.fee_bp/10000+
        fmax(0,side*p->ref.hourly_rate)*filled*p->ref.mark*180/3600;
    q->cost_bp=fmax(0,10000*q->roundtrip_usd/(filled*entry));
    return isfinite(q->cost_bp);
}
const char *manual_order(Desk *d,int i,int action,double usd,const char *request_id){
    if(!d->discretionary||i<0||i>=NPAIR)return "Not a manual paper account";
    Pair *p=&d->pairs[i];Position *x=&p->pos;
    if(action==MANUAL_CANCEL){
        if(!x->order)return "No pending entry";
        if(x->reduce)return "Protective exits cannot be cancelled";
        report(d,i,"Cancelled","Manual cancel",0,0,0,0);
        x->order=0;x->cooldown=d->now+5000;p->s.direction=0;return NULL;
    }
    if(action==MANUAL_CLOSE){
        if(!x->units)return "No open manual position";
        if(x->order)return "An exit is already pending";
        snprintf(x->request_id,sizeof x->request_id,"%s",request_id);
        submit(d,i,x->units>0?-1:1,true,"Manual close");return NULL;
    }
    if(action!=MANUAL_BUY&&action!=MANUAL_SELL)return "Unknown manual action";
    if(!isfinite(usd)||usd<=0||usd>d->cfg.max_trade)return "Requested size exceeds allowed range";
    if(x->units||x->order)return "Close the position or cancel the pending entry first";
    if(d->halted||d->incomplete)return "Manual account risk halt";
    if(x->cooldown>d->now)return "Manual account cooldown";
    if(!ready(d,i))return "Fresh market data required";
    if(!margins_current(d))return "Collateral market data unavailable";
    if(p->ref.end-d->now<5000)return "Funding rollover";
    int side=action==MANUAL_BUY?1:-1;ManualQuote quote;
    if(!manual_quote(d,i,side,usd,&quote))return "Spread, available depth, or minimum lot check failed";
    if(d->balance-d->initial<=quote.entry_fee)return "Insufficient free margin";
    x->order_usd=usd;snprintf(x->request_id,sizeof x->request_id,"%s",request_id);
    p->s.direction=side;p->s.current=(Reading){.at=d->now,.side=side,.size=quote.units,
        .cost=quote.cost_bp,.gross=NAN,.net=NAN,.gate="Manual instruction"};
    p->s.hurdle=quote.cost_bp;
    submit(d,i,side,false,side>0?"Manual buy":"Manual sell");return NULL;
}
static void process(Desk *d,int i) {
    Pair *p=&d->pairs[i];
    Position *x=&p->pos;
    int side=x->order;
    if(!side) return;
    const Limits *l=&d->cfg;
    if(!x->reduce&&(!ready(d,i)||!margins_current(d)||d->halted||p->s.direction!=side||
            x->model_id!=p->s.current.model_id||
            d->now-x->sent>l->latency_ms+1500)){
        const char *why=!ready(d,i)?"Market data unavailable":
            !margins_current(d)?"Collateral check":d->halted?"Risk halt":
            p->s.current.gate&&!strcmp(p->s.current.gate,"Research disabled")?"Research disabled":
            x->model_id!=p->s.current.model_id?"Active model changed":
            d->now-x->sent>l->latency_ms+1500?"Entry expired":
            p->s.current.gate?p->s.current.gate:"Confirmation lost";
        report(d,i,"Cancelled",why,0,0,0,0);
        d->events[(d->seq-1)%AUDIT].signal=p->s.current;
        x->order=0;
        x->cooldown=d->now+5000;
        return;
    }
    if(!book_valid(d,p)||d->now<x->sent+l->latency_ms||p->book.stamp<x->sent+l->latency_ms) return;
    // Allow the first funding update after an hour boundary to settle.
    if(x->reduce&&p->ref.end<=d->now){
        if(d->now-p->ref.end<MAX_AGE) return;
        d->incomplete=true;
        x->missing_ms+=d->now-x->funded_to; x->funded_to=d->now;
        block(d,"Funding unavailable at exit");
    }
    double wanted=fabs(x->units);
    if(!x->reduce){
        exit_limits(p,d->now,&x->stop_bp,&x->target_bp,&x->hold_s);
        double risk=d->equity*l->risk_pct/100;
        double notional=fmin(l->max_trade,risk*10000/(x->stop_bp+p->s.hurdle));
        if(d->discretionary)notional=fmin(notional,x->order_usd);
        double margin=fmax(1/l->leverage,band(&p->contract,notional).initial);
        notional=fmin(notional,fmax(0,d->balance-d->initial)/(margin+p->s.hurdle/10000));
        double worst=side>0?p->book.ask[p->book.na-1].px:p->book.bid[0].px;
        wanted=fmin(p->s.current.size,notional/fmax(p->ref.mark,worst*(1+l->slip_bp/10000)+p->contract.tick));
    }
    double qty,px=execution(p,side,wanted,l->slip_bp,&qty);
    x->order=0;
    if(qty<=0||px<=0){
        if(x->reduce){x->order=side;x->sent=d->now;}
        else {report(d,i,"Rejected","Insufficient lots or margin",0,0,0,0);x->cooldown=d->now+5000;}
        return;
    }
    double fee=qty*px*l->fee_bp/10000;
    if(!x->reduce){
        double n=qty*p->ref.mark;
        double required=n*fmax(1/l->leverage,band(&p->contract,n).initial);
        if(d->balance-d->initial-fee+side*qty*(p->ref.mark-px)<required||qty*px>l->max_trade+1e-7){
            report(d,i,"Rejected","Initial margin check",0,0,0,0);
            x->cooldown=d->now+5000;return;
        }
        x->units=side*qty; x->basis=px; x->entry_fee=fee;
        x->opened=x->funded_to=d->now;
        x->peak_move=x->trade_net=0;
        d->wallet-=fee;
        report(d,i,side>0?"Open long":"Open short",x->reason,side*qty,px,fee,0);
        d->events[(d->seq-1)%AUDIT].signal=p->s.current;
    }else{
        settle(d,i);
        if(d->liquidating){
            double surcharge=qty*px*p->contract.bands[0].maintenance*.5;
            x->liquidation_fee+=surcharge;
            fee+=surcharge;
        }
        double fraction=fmin(1,qty/fabs(x->units));
        double gross=-side*qty*(px-x->basis);
        double net=gross-fee-fraction*x->entry_fee;
        x->entry_fee*=1-fraction;
        d->wallet+=gross-fee;
        x->net+=net; x->trade_net+=net;
        report(d,i,side>0?"Close short":"Close long",d->liquidating?"Liquidation":x->reason,side*qty,px,fee,net);
        x->units+=side*qty;
        if(fabs(x->units)<p->contract.lot/2){
            x->units=x->basis=x->entry_fee=0;
            x->roundtrips++; x->wins+=x->trade_net>0;
            x->cooldown=d->now+45000; x->reduce=false;
        }else{
            x->order=side; x->sent=d->now;
        }
    }
    x->paid+=fee; d->fills++;
    value_account(d);
}

void manage_pair(Desk *d,int i){
    Time now=d->now;
    Pair *p=&d->pairs[i];
    Position *x=&p->pos;
    process(d,i);
    if(x->units){
        int sign=x->units>0?1:-1;
        double price=sign>0?p->book.bid[0].px:p->book.ask[0].px;
        double move=sign*10000*(price/x->basis-1);
        if(book_valid(d,p)) x->peak_move=fmax(x->peak_move,move);
        const char *why=NULL;
        if(d->liquidating) why="Liquidation";
        else if(d->halted) why="Risk halt";
        else if(now-x->opened>=(x->hold_s?x->hold_s:180)*1000) why="Time limit";
        // A fresh mark can precede the next hourly funding message by
        // a few milliseconds. Freeze entries, but don't manufacture an exit.
        else if(!book_valid(d,p)||now-p->ref.stamp>MAX_AGE||
                now-p->contract.received>=SPEC_TTL) why="Market interruption";
        else if(move<=-(x->stop_bp?x->stop_bp:24)) why="Stop";
        else if(move>=(x->target_bp?x->target_bp:45)) why="Target";
        else if(x->peak_move>=24&&move<=x->peak_move-12) why="Trailing stop";
        else if(sign*p->s.direction<0) why="Opposing pressure";
        if(why&&!x->order) submit(d,i,-sign,true,why);
        p->gate=x->order?"Exit pending":sign>0?"Long active":"Short active";
    }else if(d->halted) p->gate="Risk halt";
    else if(x->order) p->gate="Entry pending";
    else if(x->cooldown>now) p->gate="Cooldown";
    else if(!margins_current(d)) p->gate="Collateral check";
    else if(p->s.direction&&!d->discretionary){
        submit(d,i,p->s.direction,false,p->s.current.model_id?"Validated model above costs":"Flow confirmed above costs");
        p->gate="Entry pending";
    }
}

void update_signal(Desk *,int);
void evaluate(Desk *d,Time now) {
    uint64_t begin=clock_ns();
    if(now<d->now) return;
    d->now=now;
    for(int i=0;i<NPAIR;i++) accrue(d,i);
    value_account(d);
    for(int i=0;i<NPAIR;i++){
        update_signal(d,i);
        manage_pair(d,i);
    }
    uint64_t elapsed=clock_ns()-begin;
    d->steps++; d->nanos+=elapsed;
    if(elapsed>d->max_ns) d->max_ns=elapsed;
    int bin=0;
    while(bin<15&&elapsed>(250ULL<<bin)) bin++;
    d->latency[bin]++;
}
