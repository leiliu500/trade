#include "nova.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

const char *n_groups[N_GROUPS] = {"PF_XBTUSD", "PF_ETHUSD", "PF_SOLUSD", "SPY", "QQQ"};
const char *n_reasons[N_REASONS] = {"Waiting for fresh data", "Warming up", "Signal below threshold",
  "Spread too wide", "No eligible option contract", "Cooldown", "Risk limit",
  "Options session closed", "AI policy unavailable or expired", "Insufficient liquidity or budget",
  "Another agent owns this position"};
static double clamp(double x, double a, double b) { return fmin(b, fmax(a, x)); }
uint64_t n_wall(void) {
  struct timespec t; clock_gettime(CLOCK_REALTIME, &t);
  return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}
uint64_t n_mono(void) {
  struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec;
}
void n_defaults(NConfig *c) {
  *c = (NConfig){.capital=10000,.crypto_size=100,.option_size=500,.crypto_fee_bps=5,
    .option_fee=.10,.slippage_bps=2,.drawdown_pct=2,.funding_bps_hour=1,
    .warmup_ms=20000,.cooldown_ms=30000,.fill_delay_ms=100};
}
bool n_config(NConfig *c) {
  n_defaults(c);
  const char *names[] = {"NOVA_CAPITAL", "NOVA_CRYPTO_SIZE", "NOVA_OPTION_SIZE",
    "NOVA_CRYPTO_FEE_BPS", "NOVA_OPTION_FEE", "NOVA_SLIPPAGE_BPS", "NOVA_DRAWDOWN_PCT", "NOVA_FUNDING_BPS_HOUR"};
  double *values[] = {&c->capital, &c->crypto_size, &c->option_size, &c->crypto_fee_bps,
    &c->option_fee, &c->slippage_bps, &c->drawdown_pct, &c->funding_bps_hour};
  for (int i = 0; i < 8; i++) {
    const char *s = getenv(names[i]);
    if (s) { char *end; *values[i] = strtod(s, &end); if (!*s || *end || !isfinite(*values[i])) return false; }
  }
  return c->capital >= 1000 && c->capital <= 1e8 && c->crypto_size >= 10 &&
    c->option_size >= 10 && c->crypto_size <= c->capital / 10 &&
    c->option_size <= c->capital / 10 && c->crypto_fee_bps >= 0 && c->crypto_fee_bps <= 100 &&
    c->option_fee >= 0 && c->option_fee <= 10 && c->slippage_bps >= 0 &&
    c->slippage_bps <= 100 && c->drawdown_pct > 0 && c->drawdown_pct <= 10 &&
    c->funding_bps_hour >= 0 && c->funding_bps_hour <= 100;
}
void n_init(NEngine *e, const NConfig *c, uint64_t now) {
  memset(e, 0, sizeof(*e)); e->version = N_CHECKPOINT_VERSION; e->cfg = *c;
  e->cash = e->equity = e->peak = c->capital; e->started_ms = e->now_ms = now;
  e->storage_ok = true; e->ext.since_ms=now;
  e->rule_totals.ready = e->spy_rule_totals.ready = true;
  for(int g=0;g<3;g++)e->crypto_rule_totals[g].ready=true;
  for(int g=0;g<N_GROUPS;g++)e->ext.exits[g]=n_exit_defaults(g);
  for (int g = 0; g < N_GROUPS; g++) {
    NAsset *a = &e->assets[g];
    snprintf(a->symbol, sizeof(a->symbol), "%s", n_groups[g]);
    a->group = g; a->kind = g < 3 ? CRYPTO : UNDERLYING; a->eligible = true;
    e->positions[g].asset = -1;
    for (int j = 0; j < 2; j++) snprintf(e->stats[g][j].reason, 64, "%s", n_reasons[WAIT_DATA]);
  }
  for (int i = 0; i < 3; i++) strcpy(e->stream_status[i], "Waiting for Alpaca credentials");
  strcpy(e->stream_status[0], "Waiting for Kraken public derivatives WebSocket");
}
int n_find(const NEngine *e, const char *symbol) {
  for (int i = 0; i < N_ASSETS; i++) if (*e->assets[i].symbol && !strcmp(e->assets[i].symbol, symbol)) return i;
  return -1;
}
int n_contract(NEngine *e, const NAsset *a) {
  if (a->kind != OPTION || a->group < 3 || a->group > 4 || !*a->symbol ||
      (a->direction != 1 && a->direction != -1) || !isfinite(a->strike) || a->strike <= 0) return -1;
  int i = n_find(e, a->symbol);
  if (i >= 5) { e->assets[i].eligible = true; return i; }
  for (i = 5; i < N_ASSETS; i++) {
    bool used = false;
    for (int g = 3; g < 5; g++) if (e->positions[g].asset == i) used = true;
    if (!used && (!*e->assets[i].symbol || !e->assets[i].eligible)) {
      e->assets[i] = *a; e->assets[i].valid = false; e->assets[i].eligible = true;
      return i;
    }
  }
  return -1;
}
void n_event(NEngine *e, int g, int owner, int i, const char *kind, const char *reason,
             double price, double qty, double net, double fee, double signal, uint64_t latency) {
  NEvent *v = &e->events[e->event_seq % N_EVENTS];
  *v = (NEvent){.seq = ++e->event_seq, .at_ms = e->now_ms, .group = g, .agent = owner,
    .price = price, .qty = qty, .net = net, .fee = fee, .signal = signal, .latency_ms = latency};
  snprintf(v->symbol, 32, "%s", i >= 0 ? e->assets[i].symbol : n_groups[g]);
  snprintf(v->kind, 24, "%s", kind); snprintf(v->reason, 64, "%s", reason);
  v->side=e->positions[g].side;
  if(!strcmp(kind,"exit"))v->funding=e->positions[g].funding;
  e->ext.event_meta[(v->seq-1)%N_EVENTS]=e->ext.trades[g];
  NRuleTotals *totals=N_TOTALS(e,g);
  if(!n_rule_record(totals,v,e->ext.trades[g].entry_seq)) {
    e->storage_ok=false;totals->ready=false;
    atomic_store(&nr.storage_failed,true); /* latch; stream publication cannot clear it */
  }
  if(!strcmp(kind,"ai_policy")) {
    NTradeMeta *m=&e->ext.event_meta[(v->seq-1)%N_EVENTS];memset(m,0,sizeof(*m));
    m->strategy_version=N_VERSION;m->policy=e->policies[g];m->exits=e->ext.exits[g];
  }
}
static bool fresh(const NEngine *e, const NAsset *a) {
  return a->valid && e->now_ms >= a->recv_ms && e->now_ms - a->recv_ms <= 5000 &&
    a->source_ms <= e->now_ms + 1000 && (a->source_ms >= e->now_ms || e->now_ms - a->source_ms <= 5000);
}
static double multiplier(const NAsset *a) { return a->kind == OPTION ? 100 : 1; }
static double fee(const NEngine *e, const NAsset *a, double price, double qty) {
  return a->kind == OPTION ? e->cfg.option_fee * qty : price * qty * e->cfg.crypto_fee_bps / 10000;
}
static void accrue(NEngine *e) {
  for(int g=0;g<3;g++) {
    NPosition *p=&e->positions[g];
    if(p->qty>0&&p->accrued_ms&&e->now_ms>p->accrued_ms) {
      /* Unified public ticker omits settlement funding. Charge a disclosed
         conservative cost estimate on both sides; never invent funding credits. */
      p->funding+=p->qty*e->assets[g].mid*e->cfg.funding_bps_hour/10000*
        (double)(e->now_ms-p->accrued_ms)/3600000;
      p->accrued_ms=e->now_ms;
    }
  }
}
static double available(const NEngine *e,int current) {
  double reserved=0;
  for(int g=0;g<N_GROUPS;g++) {
    const NPosition *p=&e->positions[g];
    if(g<3&&p->qty>0)reserved+=p->qty*fmax(p->entry,e->assets[g].mid);
    else if(g!=current&&p->pending==1)reserved+=g<3?e->cfg.crypto_size:e->cfg.option_size;
  }
  return fmax(0,fmin(e->cash,e->equity)-reserved);
}
static bool flat(const NEngine *e) {
  for(int g=0;g<N_GROUPS;g++)if(e->positions[g].asset>=0||e->positions[g].qty!=0||e->positions[g].pending!=0)return false;
  return true;
}
static void risk_event(NEngine *e,const char *kind,const char *reason) {
  n_event(e,0,0,-1,kind,reason,e->peak,0,0,0,0,0);
  NEvent *v=&e->events[(e->event_seq-1)%N_EVENTS];strcpy(v->symbol,"PORTFOLIO");
  memset(&e->ext.event_meta[(v->seq-1)%N_EVENTS],0,sizeof(NTradeMeta));
}
double n_drawdown_limit(const NEngine *e){return e->daily_risk.enabled?e->daily_risk.drawdown_pct:e->cfg.drawdown_pct;}
bool n_daily_risk_pending(const NEngine *e){return e->daily_risk.enabled&&e->now_ms>=e->daily_risk.next_reset_ms;}
bool n_configure_daily_risk(NEngine *e,double percent) {
  if(!e->storage_ok||!isfinite(percent)||percent<=0||percent>10)return false;
  if(e->daily_risk.enabled&&e->daily_risk.drawdown_pct==percent)return true;
  if(!e->daily_risk.enabled)e->daily_risk.next_reset_ms=(e->now_ms/86400000+1)*86400000;
  e->daily_risk.enabled=true;e->daily_risk.drawdown_pct=percent;
  char reason[64];snprintf(reason,sizeof(reason),"Authorized %.2f%% daily limit; renew at 00:00 UTC",percent);
  risk_event(e,"risk_config",reason);return true;
}
static void mark(NEngine *e) {
  e->equity = e->cash;
  for (int g = 0; g < N_GROUPS; g++) {
    NPosition *p = &e->positions[g];
    if (p->qty > 0 && p->asset >= 0) {
      NAsset *a = &e->assets[p->asset];
      double price = (p->side>0?a->bid:a->ask) * (1 - p->side*e->cfg.slippage_bps / 10000);
      e->equity += (g<3?(price-p->entry)*p->qty*p->side:price*p->qty*multiplier(a))
        - fee(e, a, price, p->qty) - p->funding;
    }
  }
  e->peak = fmax(e->peak, e->equity);
  double dd = e->peak > 0 ? 100 * (e->peak - e->equity) / e->peak : 100;
  e->max_dd = fmax(e->max_dd, dd);
  if (dd >= n_drawdown_limit(e)) e->halted = true;
  /* Do not forgive an unclosed loss or mark stale overnight positions as flat.
     Pending fills are cancelled; existing positions keep their normal management. */
  if(n_daily_risk_pending(e)&&e->storage_ok&&flat(e)&&isfinite(e->cash)&&e->cash>0) {
    e->peak=e->equity=e->cash;e->halted=false;
    e->daily_risk.next_reset_ms=(e->now_ms/86400000+1)*86400000;
    risk_event(e,"risk_daily_reset","Daily paper risk renewed after UTC midnight; account flat");
  }
}
static void skip(NEngine *e, int g, int agent, Reason r) {
  e->stats[g][agent].skipped[r]++;e->ext.performance[g][agent].skipped[r]++;
  snprintf(e->stats[g][agent].reason, 64, "%s", n_reasons[r]);
}
static double legacy_signal(const NEngine *e, int g, int agent) {
  const NAsset *a = &e->assets[g];
  /* Every root uses only its own book, price path and trade flow. */
  double trend = tanh(a->impulse), absorption = tanh(.7 * a->pressure + .6 * a->flow),
    elasticity = -tanh(a->stretch) * (1 - fmin(.85, fabs(trend)));
  if (agent) {
    const double *w = e->ext.trades[g].policy.weights;
    return w[0] * trend + w[1] * absorption + w[2] * elasticity;
  }
  switch (g) {
  case 0: return .62 * trend + .28 * absorption + .10 * elasticity;
  case 1: return .45 * trend + .35 * absorption + .20 * elasticity;
  case 2: return .40 * trend + .50 * absorption + .10 * elasticity;
  case 3: return .35 * trend + .30 * absorption + .35 * elasticity; /* SPY balance/reclaim */
  default: return .65 * trend + .25 * absorption + .10 * elasticity; /* QQQ acceleration */
  }
}
static const char *entry_block(const NEngine *e,int g,int agent,int direction,const NFeatures *features,
                               const double values[3],NPolicy *policy,NCryptoSetup *setup) {
  if(n_selective_crypto(e,g))
    return n_crypto_setup(e,g,direction,features,agent?NULL:policy,setup);
  if(g==4) {
    const char *why=n_qqq_entry_block(e,direction);
    if(why||agent)return why;
    if(direction*features->features[1]<.20)return "QQQ direction too noisy";
    return n_qqq_trend_block(e,direction,policy);
  }
  if(g==3&&!agent)return n_spy_entry_block(e,direction,features,values,policy);
  return NULL;
}
static bool session(const NEngine *e, bool entry) {
  return e->calendar_checked_ms && e->now_ms >= e->calendar_checked_ms &&
    e->now_ms - e->calendar_checked_ms <= 120000 && e->now_ms >= e->market_open_ms &&
    e->now_ms + (entry ? 900000 : 300000) < e->market_close_ms;
}
static int select_asset(NEngine *e, int g, int agent, double s, bool *cost_blocked) {
  if (g < 3) return g;
  int best = -1; double score = 1e30;
  for (int i = 5; i < N_ASSETS; i++) {
    NAsset *a = &e->assets[i];
    if (a->group != g || !a->eligible || !fresh(e, a) ||
        a->expiry_ms <= e->now_ms + 3600000 || a->direction != (s > 0 ? 1 : -1) ||
        a->aq < 1 || a->ask * 100 + e->cfg.option_fee > e->cfg.option_size) continue;
    double spread = (a->ask - a->bid) / a->mid;
    if (spread > .08) continue;
    if(g==4&&!agent&&n_qqq_range(e,i)<2*n_option_cost(e,a)) {
      *cost_blocked=true;continue;
    }
    /* Penalize expensive spread and distant strikes/expiry independently of underlying score.
       No synthetic Greeks or option-flow signal is inferred from indicative data. */
    double dte=(double)(a->expiry_ms-e->now_ms)/86400000;
    double rank = fabs(a->strike / e->assets[g].mid - 1) + spread * .5 + fabs(dte-(g==3?3:4))*.001;
    if (rank < score) { best = i; score = rank; }
  }
  return best;
}
static void clear_pending(NEngine *e, int g, const char *reason) {
  NPosition *p = &e->positions[g];
  n_event(e, g, p->owner, p->asset, "cancel", reason, 0, 0, 0, 0, p->signal, 0);
  p->pending = 0; p->asset = -1; p->last_close_ms = e->now_ms;
}
static void manage(NEngine *e, int g, int quote_asset) {
  NPosition *p = &e->positions[g];
  if (p->asset < 0 || p->asset != quote_asset) return;
  NAsset *a = &e->assets[p->asset];
  if (!fresh(e, a)) return;
  NStats *st = &e->stats[g][p->owner];
  NTradeMeta *m=&e->ext.trades[g];
  bool spy=n_directional_spy(g,p->owner,&m->policy)&&m->strategy_version==N_VERSION;
  bool qqq=g==4&&!p->owner&&m->strategy_version==N_VERSION&&m->policy.revision==N_QQQ_REVISION;
  if (p->pending == 1 && e->now_ms >= p->due_ms) {
    NFeatures preview;
    const NFeatures *features=&e->ext.features[g];
    if(spy||qqq||n_selective_crypto(e,g)) {
      n_fill_features(e,g,&preview);
      features=&preview;
    }
    double values[3],current=n_decision_score(g,p->owner,&m->policy,features,values);
    if(g>=3||n_selective_crypto(e,g)) {
      int direction=g<3?p->side:a->direction;
      NCryptoSetup setup=N_WAIT;
      const char *blocked=(spy||g<3)&&current*direction<m->policy.threshold?NULL:
        entry_block(e,g,p->owner,direction,features,values,&m->policy,&setup);
      if(g<3&&!blocked&&current*direction>=m->policy.threshold&&setup!=e->pending_setup[g])
        blocked="Crypto setup changed before fill";
      if(current*direction<m->policy.threshold||blocked) {
        skip(e,g,p->owner,WEAK_SIGNAL);
        clear_pending(e,g,blocked?blocked:g<3?"Crypto score below frozen threshold":
          g==4?"QQQ score below frozen threshold":"SPY score below frozen threshold");return;
      }
    }
    double limit = g < 3 ? .005 : .08;
    if (e->halted || !e->storage_ok || n_daily_risk_pending(e) || (g >= 3 && !session(e, true)) ||
        !fresh(e, &e->assets[g]) || (a->ask - a->bid) / a->mid > limit ||
        (p->owner && m->policy.expires_ms <= e->now_ms) ||
        current * (g < 3 ? p->side : a->direction) < 0 ||
        (g >= 3 && (!a->eligible || a->expiry_ms <= e->now_ms + 3600000))) {
      clear_pending(e, g, "Entry eligibility changed"); return;
    }
    double range=qqq?n_qqq_range(e,p->asset):0;
    if(qqq&&range<2*n_option_cost(e,a)) {
      skip(e,g,p->owner,WIDE_SPREAD);clear_pending(e,g,"QQQ premium range below twice cost");return;
    }
    double price = (p->side>0?a->ask:a->bid) * (1 + p->side*e->cfg.slippage_bps / 10000), mult = multiplier(a);
    double cap = fmin(g < 3 ? e->cfg.crypto_size : e->cfg.option_size, available(e,g));
    double unit_fee = fee(e, a, price, 1);
    double liquidity=p->side>0?a->aq:a->bq;
    double qty = fmin(cap / (price * mult + unit_fee), liquidity * (g < 3 ? .25 : 1));
    qty = g < 3 ? floor(qty * 1e8) / 1e8 : floor(qty);
    if(qqq) {
      bool reduced=range<4*n_option_cost(e,a)||range>=750;
      if(reduced)qty=fmin(qty,1);
      size_t used=strlen(m->policy.rationale);
      snprintf(m->policy.rationale+used,sizeof(m->policy.rationale)-used,
        " | premium range/cost %.1f/%.1f bps%s",range,n_option_cost(e,a),reduced?" | one-contract cap":"");
    }
    if (qty <= 0 || (g < 3 && qty * price < 1)) {
      skip(e, g, p->owner, NO_LIQUIDITY); clear_pending(e, g, "Insufficient fill liquidity or cash"); return;
    }
    p->qty = qty; p->entry = price; p->entry_fee = fee(e, a, price, qty);
    p->opened_ms = p->accrued_ms = e->now_ms; p->pending = 0;
    double costs=g<3?n_crypto_cost(e,g):n_option_cost(e,a);
    m->cost_bps=costs;m->entry_price=p->entry;m->entry_fee=p->entry_fee;m->opened_ms=p->opened_ms;m->entry_underlying=e->assets[g].mid;
    m->entry_spread_bps=(a->ask-a->bid)/a->mid*10000;
    p->stop_bps=g<3?fmin(100,fmax(costs*2,features->noise_bps*4)):(g==3?1200:1500);
    p->target_bps=g<3?fmax(costs*m->exits.target_cost_multiple,features->noise_bps*5):
      fmax(g==3?1200:1800,costs*m->exits.target_cost_multiple);
    m->entry_seq=e->event_seq+1;
    if(g>=3||n_selective_crypto(e,g)) {
      /* Intent events retain intent features; fills record the evidence actually used. */
      p->signal=current;
      memcpy(m->entry_features,values,sizeof(m->entry_features));
    }
    e->ext.performance[g][p->owner].entries++;
    e->cash -= (g<3?0:price*qty*mult) + p->entry_fee;
    st->entries++; st->fees += p->entry_fee; e->fills++; e->fill_ms += e->now_ms - p->intent_ms;
    n_event(e, g, p->owner, p->asset, "entry", g<3?n_crypto_rule(e):n_current_rule(g,p->owner), price, qty, 0, p->entry_fee, p->signal, e->now_ms - p->intent_ms);
  }
  if (p->qty <= 0) return;
  double price = (p->side>0?a->bid:a->ask) * (1 - p->side*e->cfg.slippage_bps / 10000);
  double change = p->side * (price / p->entry - 1) * 10000;
  double net_bps=(p->side*(price-p->entry)*p->qty*multiplier(a)-p->entry_fee-
    fee(e,a,price,p->qty)-p->funding)/(p->entry*p->qty*multiplier(a))*10000;
  m->mfe_bps=fmax(m->mfe_bps,net_bps);m->mae_bps=fmin(m->mae_bps,net_bps);
  double exit_score=n_decision_score(g,p->owner,&m->policy,&e->ext.features[g],m->exit_features);
  if(m->strategy_version==2)exit_score=legacy_signal(e,g,p->owner);
  bool reversed=fresh(e,&e->assets[g])&&exit_score*(g<3?p->side:a->direction)<-.35;
  if(reversed) {
    if(!m->reversal_since_ms||e->now_ms-m->reversal_last_ms>5000)m->reversal_since_ms=e->now_ms;
    m->reversal_last_ms=e->now_ms;
  } else m->reversal_since_ms=m->reversal_last_ms=0;
  if (!p->pending) {
    const char *why = NULL;
    if (e->halted) why = "Portfolio drawdown stop";
    else if (!e->storage_ok) why = "Persistence unavailable";
    else if (g >= 3 && (!session(e, false) || a->expiry_ms <= e->now_ms + 3600000)) why = "Options session exit";
    else if (change <= -p->stop_bps) why = "Protective stop";
    else if (change >= p->target_bps) why = "Profit target";
    else if (e->now_ms - p->opened_ms >= (g < 3 ? 3600000ULL : 1200000ULL)) why = "Maximum holding time";
    else if(spy&&m->policy.revision==N_SPY_POLICY_REVISION&&net_bps<0&&net_bps<=-m->cost_bps&&
            fresh(e,&e->assets[3])&&n_spy_invalidated(e,a->direction))why="SPY trend invalidated";
    /* After one signal window, retire a losing setup that has never
       earned enough to arm gain protection. The normal delayed exit applies. */
    else if(spy&&e->now_ms-p->opened_ms>=N_SPY_FOLLOW_MS&&m->mfe_bps<1.5*m->cost_bps&&
            net_bps<0&&net_bps<=-m->cost_bps)why="SPY no follow-through";
    else if(m->strategy_version==2 && e->now_ms-p->opened_ms>=120000 && reversed)why="Signal reversal";
    else if(m->strategy_version==N_VERSION && e->now_ms-p->opened_ms>=(uint64_t)(m->exits.min_hold_s*1000) &&
      m->reversal_since_ms && e->now_ms-m->reversal_since_ms>=(uint64_t)(m->exits.reversal_s*1000))why="Persistent reversal";
    else if(m->strategy_version==N_VERSION && m->mfe_bps>=m->cost_bps*1.5 && net_bps>0 &&
      net_bps<=m->mfe_bps-fmax(m->cost_bps,m->mfe_bps*.5))why="Protect net gain";
    if(!why&&g<3&&m->strategy_version==N_VERSION&&net_bps>0)
      why=n_crypto_gain_exit(e,g,net_bps);
    if(!why&&qqq&&fresh(e,&e->assets[4]))why=n_qqq_exit(e,a->direction,net_bps);
    if (why) {
      p->pending = -1; p->due_ms = e->now_ms + e->cfg.fill_delay_ms; p->intent_ms = e->now_ms;
      snprintf(p->exit_reason, 32, "%s", why);
      n_event(e, g, p->owner, p->asset, "exit_intent", why, price, p->qty, 0, 0, p->signal, 0);
    }
  } else if (p->pending == -1 && e->now_ms >= p->due_ms) {
    /* Require enough observed bid liquidity; retain the position instead of inventing a fill. */
    if ((p->side>0?a->bq:a->aq) < p->qty) { snprintf(st->reason, 64, "Exit waiting for opposite-side liquidity"); return; }
    double f = fee(e, a, price, p->qty), gross = (price - p->entry) * p->qty * p->side * multiplier(a);
    double net = gross - f - p->entry_fee - p->funding;
    e->cash += (g<3?gross:price*p->qty*multiplier(a)) - f - p->funding;
    st->closed++; st->wins += net > 0; st->net += net; st->gross += gross; st->fees += f;
    st->funding+=p->funding;
    st->win_sum += fmax(0, net); st->loss_sum += fmax(0, -net); st->sum_sq += net * net;
    e->fills++; e->fill_ms += e->now_ms - p->intent_ms;
    n_event(e, g, p->owner, p->asset, "exit", p->exit_reason, price, p->qty, net, f, p->signal, e->now_ms - p->intent_ms);
    if(m->strategy_version==N_VERSION) {
      NStats *v=&e->ext.performance[g][p->owner];v->closed++;v->wins+=net>0;v->net+=net;v->gross+=gross;
      v->fees+=p->entry_fee+f;v->funding+=p->funding;v->win_sum+=fmax(0,net);v->loss_sum+=fmax(0,-net);
    }
    e->next_owner[g] = 1 - p->owner;
    *p = (NPosition){.asset = -1, .last_close_ms = e->now_ms};
  }
}
static void decide(NEngine *e, int g) {
  NAsset *a = &e->assets[g]; NPosition *p = &e->positions[g];
  for (int k = 0; k < 2; k++) {
    int j = (e->next_owner[g] + k) % 2;
    NPolicy policy=j?e->policies[g]:n_baseline(g);
    double values[3],s=n_decision_score(g,j,&policy,&e->ext.features[g],values);
    e->stats[g][j].signal=s;
    if (p->asset >= 0) { skip(e, g, j, ALLOCATED); continue; }
    if (e->halted || !e->storage_ok) { skip(e, g, j, RISK_LIMIT); continue; }
    if(n_daily_risk_pending(e)) {skip(e,g,j,RISK_LIMIT);snprintf(e->stats[g][j].reason,64,"Daily renewal waiting for flat account");continue;}
    if (!fresh(e, a)) { skip(e, g, j, WAIT_DATA); continue; }
    if (a->samples < 20 || e->now_ms - a->start_ms < e->cfg.warmup_ms) { skip(e, g, j, WARMUP); continue; }
    if (g >= 3 && !session(e, true)) { skip(e, g, j, SESSION_CLOSED); continue; }
    if (j && e->policies[g].expires_ms <= e->now_ms) { skip(e, g, j, AI_EXPIRED); continue; }
    uint64_t cooldown=n_selective_crypto(e,g)?N_CRYPTO_COOLDOWN_MS:e->cfg.cooldown_ms;
    if (p->last_close_ms && e->now_ms - p->last_close_ms < cooldown) { skip(e, g, j, COOLDOWN); continue; }
    if (fabs(s) < policy.threshold) { skip(e, g, j, WEAK_SIGNAL); continue; }
    NCryptoSetup setup=N_WAIT;
    const char *blocked=entry_block(e,g,j,s>0?1:-1,&e->ext.features[g],values,&policy,&setup);
    if(blocked){skip(e,g,j,WEAK_SIGNAL);snprintf(e->stats[g][j].reason,64,"%s",blocked);continue;}
    bool cost_blocked=false;
    int i=select_asset(e,g,j,s,&cost_blocked);
    if(i<0) {
      skip(e,g,j,cost_blocked?WIDE_SPREAD:NO_CONTRACT);
      if(cost_blocked)snprintf(e->stats[g][j].reason,64,"QQQ needs 20s premium range covering twice cost");
      continue;
    }
    NAsset *x = &e->assets[i];
    if ((x->ask - x->bid) / x->mid > (g < 3 ? .005 : .08)) { skip(e, g, j, WIDE_SPREAD); continue; }
    int side=g<3&&s<0?-1:1;
    if ((side>0?x->aq:x->bq) <= 0 || available(e,g) < (g < 3 ? 1 : x->ask * 100 + e->cfg.option_fee)) { skip(e, g, j, NO_LIQUIDITY); continue; }
    *p = (NPosition){.asset = i, .owner = j, .pending = 1, .side=side, .signal = s,
      .due_ms = e->now_ms + e->cfg.fill_delay_ms, .intent_ms = e->now_ms, .last_close_ms = p->last_close_ms};
    NTradeMeta *m=&e->ext.trades[g];*m=(NTradeMeta){.strategy_version=N_VERSION,
      .policy=policy,.exits=j?e->ext.exits[g]:n_exit_defaults(g)};
    if(n_selective_crypto(e,g)) {
      NExitPolicy defaults=n_exit_defaults(g);
      m->exits.min_hold_s=defaults.min_hold_s;m->exits.reversal_s=defaults.reversal_s;
    }
    memcpy(m->entry_features,values,sizeof(m->entry_features));
    snprintf(e->stats[g][j].reason, 64, "Entry queued; waiting for next quote");
    const char *rule="Asset policy signal";
    if(n_selective_crypto(e,g)) {
      e->pending_setup[g]=setup;
      rule=setup==N_WAIT?n_crypto_rule(e):n_crypto_setup_name(setup);
    }
    else if(g==4||n_directional_spy(g,j,&policy))rule=n_current_rule(g,j);
    n_event(e, g, j, i, "entry_intent", rule, side>0?x->ask:x->bid, 0, 0, 0, s, 0);
  }
}
void n_quote(NEngine *e, int i, double bid, double ask, double bq, double aq, uint64_t source, uint64_t recv) {
  uint64_t start = n_mono();
  if (i < 0 || i >= N_ASSETS) { e->invalid++; return; }
  NAsset *a = &e->assets[i];
  if (!isfinite(bid) || !isfinite(ask) || !isfinite(bq) || !isfinite(aq) ||
      bid <= 0 || ask < bid || ask > 1e9 || bq < 0 || aq < 0 ||
      bq > 1e12 || aq > 1e12 || !source || source > recv + 1000 ||
      (source < recv && recv - source > 5000) || source < a->source_ms || recv < e->now_ms ||
      (source == a->source_ms && bid == a->bid && ask == a->ask && bq == a->bq && aq == a->aq)) {
    e->invalid++; return;
  }
  e->now_ms = recv;
  bool reset = !a->valid || (a->recv_ms && recv - a->recv_ms > 120000);
  double mid = (bid + ask) / 2, dt = reset ? 1 : (double)(recv - a->recv_ms) / 1000;
  if (reset) {
    a->start_ms = recv; a->samples = 0; a->fast = a->slow = mid;
    a->variance = 1e-8; a->pressure = a->flow = a->impulse = a->stretch = 0;
  } else {
    double r = log(mid / a->mid), vf = 1 - exp(-dt / 20);
    a->variance += vf * (r * r - a->variance);
    double fast_tau = a->group == 4 ? 4 : 10, slow_tau = a->group == 3 ? 90 : 60;
    a->fast += (1 - exp(-dt / fast_tau)) * (mid - a->fast);
    a->slow += (1 - exp(-dt / slow_tau)) * (mid - a->slow);
    a->flow *= exp(-dt / 20);
  }
  double imbalance = bq + aq > 0 ? (bq - aq) / (bq + aq) : 0;
  a->pressure += (1 - exp(-fmax(dt, .001) / 3)) * (imbalance - a->pressure);
  double noise = fmax(.0001, sqrt(a->variance));
  a->impulse = clamp((a->fast / a->slow - 1) / noise, -8, 8);
  a->stretch = clamp((mid / a->slow - 1) / (noise * 3), -8, 8);
  a->bid = bid; a->ask = ask; a->bq = bq; a->aq = aq; a->mid = mid;
  a->source_ms = source; a->recv_ms = recv; a->valid = true; a->samples++; e->ticks++;
  if(i<N_GROUPS)n_features(e,i,reset);
  if(a->group==4)n_qqq_observe(e,i,reset);
  /* Bounded sampled capture; the storage worker performs all JSON/SQL work. */
  if(!e->ext.capture_at[i]||recv-e->ext.capture_at[i]>=1000) {
    NCapture *c=&e->ext.captures[e->ext.capture_seq%N_CAPTURE];
    *c=(NCapture){.seq=++e->ext.capture_seq,.at_ms=recv,.source_ms=source,.asset=i,
      .bid=bid,.ask=ask,.bq=bq,.aq=aq,.flow=a->flow};
    memcpy(c->features,e->ext.features[a->group].features,sizeof(c->features));
    memcpy(c->symbol,a->symbol,sizeof(c->symbol));e->ext.capture_at[i]=recv;
  }
  accrue(e); mark(e); manage(e, a->group, i); mark(e); decide(e, a->group);
  uint64_t elapsed = n_mono() - start; e->decision_ns += elapsed;
  if (elapsed > e->decision_max_ns) e->decision_max_ns = elapsed;
  unsigned bucket = 0; for (uint64_t v = elapsed; v > 1 && bucket < 31; v >>= 1) bucket++;
  e->latency_buckets[bucket]++;
}
void n_trade(NEngine *e, int i, double price, double qty, uint64_t at) {
  if (i < 0 || i >= N_ASSETS || !isfinite(price) || !isfinite(qty) || price <= 0 || qty <= 0 || qty > 1e12) return;
  NAsset *a = &e->assets[i];
  if (!fresh(e, a) || at <= a->trade_ms || at > e->now_ms + 1000 || (at < e->now_ms && e->now_ms - at > 5000)) return;
  double side = price >= a->ask ? 1 : price <= a->bid ? -1 : price > a->last_trade ? 1 : price < a->last_trade ? -1 : 0;
  double weight = fmin(.5, qty / fmax(1e-8, a->bq + a->aq));
  a->flow = clamp((1 - weight) * a->flow + weight * side, -1, 1);
  a->last_trade = price; a->trade_ms = at;
  if(i>=3&&i<N_GROUPS&&at>=e->market_open_ms&&at<e->market_close_ms) {
    NFeatures *f=&e->ext.features[i];
    if(f->session_ms==e->market_open_ms){f->turnover+=price*qty;f->volume+=qty;}
  }
}
void n_tick(NEngine *e, uint64_t now) {
  if (now < e->now_ms) return;
  e->now_ms = now;
  for (int g = 0; g < N_GROUPS; g++) {
    NPosition *p = &e->positions[g];
    if (p->pending == 1 && now - p->intent_ms > (g < 3 ? 30000ULL : 10000ULL)) clear_pending(e, g, "Entry quote timeout");
  }
  accrue(e); mark(e);
}
/* Explicit operator action only. Never invoked by ticks, reconnects or startup. */
bool n_resume_paper(NEngine *e) {
  if(!e->halted||!e->storage_ok||!isfinite(e->cash)||e->cash<=0)return false;
  if(!flat(e))return false;
  char reason[64];snprintf(reason,sizeof(reason),"Authorized resume; prior peak %.6f",e->peak);
  e->equity=e->peak=e->cash;e->halted=false;
  risk_event(e,"risk_resume",reason);
  return true;
}
void n_disconnect(NEngine *e, int ch) {
  e->stream_up[ch] = false;
  if(ch==0)memset(e->trend,0,sizeof(e->trend));
  if(ch==UNDERLYING)e->qqq.count=0;
  if(ch==OPTION)memset(e->qqq.quotes,0,sizeof(e->qqq.quotes));
  for (int i = 0; i < N_ASSETS; i++) if ((int)e->assets[i].kind == ch) e->assets[i].valid = false;
  for (int g = 0; g < N_GROUPS; g++) if (e->positions[g].pending == 1 &&
    ((g < 3 && ch == 0) || (g >= 3 && ch != 0))) clear_pending(e, g, "Stream disconnected");
}
void n_revalidate(NEngine *e) {
  for (int i = 0; i < N_ASSETS; i++) { e->assets[i].valid = false; e->assets[i].source_ms = 0; e->assets[i].samples = 0; }
  for (int ch = 0; ch < 3; ch++) n_disconnect(e, ch);
  e->calendar_checked_ms = 0;
}
