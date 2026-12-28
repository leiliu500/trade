#include "research.h"
#include <limits.h>

#define TENORS 29
#define EVENT .015
typedef struct {
  int width, floor;
  double delta, tver, decay, skew, credit, inversion, touch, capture, loss;
  double caps[4];
} Policy;
static const Policy spy = {1, 3, .18, .002, .001, 1.01, .055, .025, .38, .50, 1.5,
                            {.006, .0005, .65, .065}};
static const Policy qqq = {2, 4, .16, .0025, .0015, 1.015, .075, .018, .32, .45, 1.25,
                            {.004, .0004, .50, .055}};
typedef struct {
  const ROption *leg[4];
  int days, count;
  double atm, credit, delta, gamma, vega, theta, spr, tsid, eip, tsa;
} Candidate;
typedef struct {
  const RChain *chain;
  const ROption *atm[TENORS];
  uint64_t day;
} Surface;

static bool usable(const ROption *o, uint64_t at) {
  return o->at && o->at <= at && at-o->at <= 90000 && o->strike > 0 && o->strike < 1e6 &&
      o->iv > 0 && o->iv < 100 && o->bid > 0 && o->ask >= o->bid && o->ask < 1e6 &&
      o->bs >= 1 && o->as >= 1 && o->bs < 1e10 && o->as < 1e10 &&
      o->gamma >= 0 && o->gamma < 1e6 && o->vega >= 0 && o->vega < 1e9 &&
      fabs(o->theta) < 1e6 && fabs(o->delta) > 0 && fabs(o->delta) < 1 &&
      o->put == (o->delta < 0);
}

static unsigned surface(Surface *s, const RChain *chain) {
  *s = (Surface){.chain=chain, .day=chain->at/R_DAY};
  unsigned expiries = 0;
  for (unsigned i=0; i<chain->count; ++i) {
    const ROption *o = &chain->quotes[i];
    if (o->day <= s->day || o->day >= s->day+TENORS || !usable(o, chain->at)) continue;
    int d = (int)(o->day - s->day);
    double gap = fabs(fabs(o->delta) - .50);
    if (gap > .08) continue;
    const ROption *best = s->atm[d];
    double prior = best ? fabs(fabs(best->delta)-.50) : 1;
    if (gap < prior || (gap == prior && strcmp(o->symbol, best->symbol) < 0)) {
      expiries += !best;
      s->atm[d] = o;
    }
  }
  return expiries;
}

static int neighbor(const Surface *s, int d, int dir) {
  for (int i=d+dir; i>0 && i<TENORS; i+=dir)
    if (s->atm[i]) return i;
  return 0;
}

static double variance(const Surface *s, int d) {
  double iv = s->atm[d]->iv;
  return iv * iv * d / 365;
}

/* Model-relative: the bracketing ATM expiries are the non-event reference. */
static double event_move(const Surface *s, int d) {
  if (d <= 0 || d >= TENORS || !s->atm[d]) return NAN;
  int left = neighbor(s, d, -1), right = neighbor(s, d, 1);
  if (!left || !right) return NAN;
  double base = variance(s,left) + (variance(s,right)-variance(s,left))*(d-left)/(right-left);
  return sqrt(fmax(0, variance(s,d) - base));
}

static const ROption *choose(const Surface *s, int d, bool put, double delta, double strike) {
  const ROption *best = NULL;
  double gap = 1;
  for (unsigned i=0; i<s->chain->count; ++i) {
    const ROption *o = &s->chain->quotes[i];
    if (o->day != s->day+d || o->put != put || !usable(o,s->chain->at)) continue;
    if (strike > 0) {
      if (fabs(o->strike - strike) < .0001) return o;
      continue;
    }
    double diff = fabs(fabs(o->delta)-delta);
    if (diff <= .03 && (diff < gap || (best && diff == gap && o->strike < best->strike))) {
      best = o;
      gap = diff;
    }
  }
  return best;
}

static void greeks(Candidate *x) {
  for (int i=0; i<x->count; ++i) {
    const ROption *o = x->leg[i];
    double weight = (i%2 ? 100 : -100);
    x->delta += weight*o->delta;
    x->gamma += weight*o->gamma;
    x->theta += weight*o->theta;
    x->vega += weight*o->vega;
  }
}

static const char *candidate(const Surface *s, const Policy *rule, const RCosts *c,
                             int d, Candidate *x) {
  int later = neighbor(s,d,1);
  if (!later) return "Awaiting next ATM expiry";
  const ROption *put = choose(s,d,true,rule->delta,0);
  if (!put || put->strike <= rule->width) return "Missing put delta";
  *x = (Candidate){.days=d, .count=2, .atm=s->atm[d]->strike,
                   .spr=put->iv/s->atm[d]->iv, .tsid=s->atm[d]->iv-s->atm[later]->iv};
  x->leg[0] = put;
  x->leg[1] = choose(s,d,true,0,put->strike-rule->width);
  if (!x->leg[1]) return "Missing put wing";
  if (rule == &qqq) {
    x->eip = event_move(s,d);
    if (!isfinite(x->eip) || x->eip >= EVENT) return "Event IV exclusion or missing brackets";
    const ROption *probe = choose(s,d,false,rule->delta-.025,0);
    if (!probe) return "Missing call delta";
    x->tsa = put->iv - probe->iv;
    double target = fmax(.05, rule->delta - .025 - fmax(0,-x->tsa));
    const ROption *call = choose(s,d,false,target,0);
    if (!call || call->delta >= fabs(put->delta) || call->strike <= put->strike)
      return "Asymmetric call unavailable";
    x->leg[2] = call;
    x->leg[3] = choose(s,d,false,0,call->strike+rule->width);
    if (!x->leg[3]) return "Missing call wing";
    x->count = 4;
  }
  greeks(x);
  for (int i=0; i<x->count; ++i)
    x->credit += i%2 ? -x->leg[i]->ask*(1+c->slip) : x->leg[i]->bid*(1-c->slip);
  if (x->tsid > rule->inversion) return "Term inversion";
  if (x->spr < rule->skew) return "Insufficient skew payment";
  if (x->credit < rule->credit*rule->width || x->credit >= rule->width) return "Credit to width";
  if (x->vega >= 0 || x->theta < rule->tver*fabs(x->vega)) return "Theta to vega";
  return NULL;
}

/* One whole spread basket per book. Equal quantities across QQQ expiries
   let the first basket respect a meaningful near-expiry gamma cap. */
static int size_basket(RBook *b, const RCosts *c, const Policy *rule,
                       const Candidate *basket[], int n) {
  double equity = c->capital + b->results.net;
  double load[4] = {0}, depth=INT_MAX, near=0, total=0, fees=0, shock=0;
  for (int j=0; j<n; ++j) {
    const Candidate *x = basket[j];
    load[0] += x->delta;
    load[1] += x->gamma;
    load[2] += x->vega;
    load[3] += (rule->width - x->credit)*100;
    total += fabs(x->gamma);
    if (j < 2) near += fabs(x->gamma);
    fees += 2*c->option_fee*x->count;
    for (int i=0; i<x->count; ++i)
      depth = fmin(depth, i%2 ? x->leg[i]->as : x->leg[i]->bs);
  }
  double limit = fmin(depth, equity*rule->caps[3]/(load[3]+fees));
  for (int i=0; i<4; ++i)
    if (load[i]) limit = fmin(limit, equity*rule->caps[i]/fabs(load[i]));
  if (rule == &qqq) {
    double ngs = total ? near/total : 0;
    if (ngs > .85) return 0;
    /* Use the chain ATM strike as the pricing reference for the 4% scenario. */
    double move = basket[0]->atm*.04;
    shock = fmax(0,-(load[2]*.08 + .5*load[1]*move*move));
    if (shock > 0) limit = fmin(limit, .04*equity/shock);
    if (limit >= 1) {
      r_metric(b,"NGS",ngs);
      r_metric(b,"SSRR",floor(limit)*shock/equity);
    }
  }
  if (limit < 1) return 0;
  const char *labels[] = {"PGL delta","PGL gamma","PGL vega","PGL max loss"};
  for (int i=0; i<4; ++i) r_metric(b,labels[i],fabs(load[i])*floor(limit)/equity);
  return (int)floor(limit);
}

static void reading(RBook *b, int days, const char *key, double v) {
  char name[40];
  snprintf(name,sizeof(name),"%dd %s",days,key);
  r_metric(b,name,v);
}

static void propose(RBook *b, const RCosts *c, const Policy *rule, const Surface *s) {
  Candidate valid[15];
  int n = 0;
  const char *fail = "Waiting for bracketed chain and Greeks";
  for (int d=7; d<=21; ++d) {
    if (!s->atm[d]) continue;
    const char *blocked = candidate(s,rule,c,d,&valid[n]);
    if (blocked) fail = blocked;
    else ++n;
  }
  int needed = rule == &spy ? 1 : 3;
  if (n < needed) {
    r_wait(b,fail);
    return;
  }
  const Candidate *pick[3] = {0};
  int count = 0;
  for (int i=0; !count && i<n; ++i) {
    pick[0] = &valid[i];
    if (needed == 1) count = size_basket(b,c,rule,pick,1);
    else for (int j=i+1; !count && j<n; ++j)
      for (int k=j+1; !count && k<n; ++k) {
        pick[1] = &valid[j];
        pick[2] = &valid[k];
        count = size_basket(b,c,rule,pick,3);
      }
  }
  if (!count) {
    r_wait(b,"Greek, gamma, shock, depth or loss limit");
    return;
  }
  RBasket basket = {.count=(unsigned)needed};
  uint64_t oldest = b->at;
  bool same = b->pending_ms && b->pending.count == basket.count;
  for (int j=0; j<needed; ++j) {
    const Candidate *x = pick[j];
    RSpread *spread = &basket.spreads[j];
    spread->credit = x->credit;
    spread->count = (unsigned)x->count;
    for (int i=0; i<x->count; ++i) {
      const ROption *leg = x->leg[i];
      memcpy(spread->symbols[i],leg->symbol,sizeof(leg->symbol));
      same = same && !strcmp(leg->symbol,b->pending.spreads[j].symbols[i]);
      if (leg->at < oldest) oldest = leg->at;
    }
    reading(b,x->days,"SPR",x->spr);
    reading(b,x->days,"TSID",x->tsid);
    reading(b,x->days,"CWF",x->credit/rule->width);
    reading(b,x->days,"TVER",x->theta/fabs(x->vega));
    if (rule == &qqq) {
      reading(b,x->days,"EIP",x->eip);
      reading(b,x->days,"TSA",x->tsa);
    }
  }
  if (!same || b->at-b->pending_ms > 180000) {
    r_wait(b,"Awaiting a new confirming quote");
    b->pending_ms = b->at;
    b->pending = basket;
    return;
  }
  if (oldest <= b->pending_ms) return;
  RPosition *p = &b->pos;
  *p = (RPosition){.at=b->at, .size=count, .qty=count, .basket=basket};
  for (int j=0; j<needed; ++j)
    for (int i=0; i<pick[j]->count; ++i) {
      size_t used = strlen(p->instrument);
      snprintf(p->instrument+used,sizeof(p->instrument)-used,"%s%c%s",
               used ? " / " : "", i%2 ? '+' : '-',pick[j]->leg[i]->symbol);
    }
  b->pending_ms = 0;
  b->next_entry = (s->day+1)*R_DAY;
}

static const ROption *find_leg(const Surface *s, const char *name) {
  for (unsigned i=0; i<s->chain->count; ++i) {
    const ROption *q = &s->chain->quotes[i];
    if (!strcmp(q->symbol,name) && usable(q,s->chain->at) && q->day > s->day) return q;
  }
  return NULL;
}

static void manage(RBook *b, const RCosts *c, const Policy *rule, const Surface *s) {
  RPosition *p = &b->pos;
  const char *reason = NULL;
  RStats result = {0};
  bool ready = true;
  for (unsigned j=0; j<p->basket.count; ++j) {
    const RSpread *spread = &p->basket.spreads[j];
    Candidate x = {.count=(int)spread->count};
    double debit = 0;
    for (int i=0; i<x.count; ++i) {
      const ROption *o = find_leg(s,spread->symbols[i]);
      if (!o) {
        r_skip(b,"Open · missing or stale leg, exit unpriced",true);
        return;
      }
      x.leg[i] = o;
      if (o->at <= p->intent_ms || (i%2 ? o->bs : o->as) < p->qty) ready = false;
      debit += i%2 ? -o->bid*(1-c->slip) : o->ask*(1+c->slip);
      if (i%2 == 0 && fabs(o->delta) >= rule->touch) reason = "Short delta touched";
    }
    if (debit < 0) {
      r_skip(b,"Open · inconsistent close quotes",true);
      return;
    }
    int d = (int)(x.leg[0]->day-s->day);
    greeks(&x);
    double pcf = 1 - debit/spread->credit;
    reading(b,d,"PCF",pcf);
    if (p->at != b->at && x.vega) reading(b,d,"TVER",x.theta/fabs(x.vega));
    if (d <= rule->floor) reason = "Days to expiry floor";
    if (rule == &qqq) {
      double event = event_move(s,d);
      if (p->at != b->at) reading(b,d,"EIP",event);
      if (!isfinite(event) || event >= EVENT) reason = "Event IV exclusion";
    }
    if (!reason && pcf <= -rule->loss) reason = "Credit loss limit";
    if (!reason && pcf >= rule->capture) reason = "Profit captured";
    if (!reason && (x.vega >= 0 || x.theta < rule->decay*fabs(x.vega))) reason = "Decay floor";
    result.gross += (spread->credit-debit)*100*p->qty;
    result.fees += 2*c->option_fee*x.count*p->qty;
  }
  r_mark(b,c,result.gross-result.fees);
  if (p->exit[0]) {
    if (ready) r_close(b,c,p->exit,result);
    else r_wait(b,"Exit pending · awaiting fresh quotes and depth");
    return;
  }
  if (b->halted) reason = "Drawdown halt · review required";
  if (reason) {
    p->intent_ms = b->at;
    snprintf(p->exit,sizeof(p->exit),"%s",reason);
    snprintf(b->reason,sizeof(b->reason),"Exit pending · %s",reason);
  } else r_wait(b,"Monitoring open spreads");
}

bool r_options(RBook *b, const RCosts *c, const RChain *chain) {
  if ((b->asset != SPY && b->asset != QQQ) || !chain->count || chain->count > R_MAX_QUOTES ||
      !chain->quotes || !r_observe(b,chain->at)) return false;
  Surface s;
  unsigned tenors = surface(&s,chain);
  r_metric(b,"ATM expiries",tenors);
  const Policy *rule = b->asset == SPY ? &spy : &qqq;
  if (!b->pos.at) {
    if (b->halted) r_wait(b,"Drawdown halt · review required");
    else if (b->at < b->next_entry || !chain->entry_ok) r_wait(b,"Outside daily entry schedule");
    else propose(b,c,rule,&s);
  }
  if (b->pos.at) manage(b,c,rule,&s);
  return true;
}
