#include "flux.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
const char *symbols[MARKETS] = {"PF_XBTUSD", "PF_ETHUSD", "PF_SOLUSD"};
const char *agent_names[AGENTS] = {"Impulse rider", "Liquidity absorption", "Elastic reversion",
                                   "AI policy pilot"};
Runtime runtime = {.mu = PTHREAD_MUTEX_INITIALIZER};
uint64_t wall_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_REALTIME, &t);
  return (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
uint64_t mono_ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}
void config_default(Config *c) { *c = (Config){10000, 500, 5, 1, 15, 2, 20000, 10000, 900000, 75}; }
void engine_init(Engine *e, const Config *c, uint64_t now) {
  memset(e, 0, sizeof(*e));
  e->cfg = *c;
  e->started_ms = e->now_ms = e->epoch_ms = now;
  e->equity = e->peak = c->capital;
  strcpy(e->status, "Waiting for Kraken market data");
  strcpy(e->learning, "Collecting prospective shadow evidence");
  for (int a = 0; a < AGENTS; a++)
    for (int l = 0; l < LANES; l++)
      e->agent[a].lane[l].threshold = l == 1 ? .18 : l == 2 ? .34 : .26;
  research_init(e);
  policy_init(e);
  budget_init(e);
  research_maintenance(e);
}
void engine_event(Engine *e, int a, int l, int m, const char *kind, const char *why, int side,
                  double price, double qty, double net, double fee) {
  EventQueue *q = &runtime.events;
  unsigned h = atomic_load_explicit(&q->head, memory_order_relaxed), n = (h + 1) % EVENTS;
  if (n == atomic_load_explicit(&q->tail, memory_order_acquire)) {
    atomic_fetch_add(&q->dropped, 1);
    e->halted = true;
    snprintf(e->status, sizeof(e->status), "Audit queue overflow: entries stopped");
    return;
  }
  Event *v = &q->items[h];
  *v = (Event){.at_ms = e->now_ms,
               .market = m,
               .agent = a,
               .lane = l,
               .side = side,
               .price = price,
               .qty = qty,
               .net = net,
               .fee = fee};
  if (a >= 0 && a < AGENTS && m >= 0 && m < MARKETS && l >= 0 && l < LANES) {
    PositionInfo *info = &e->research.position[a][l][m];
    bool trade = !strcmp(kind, "entry") || !strcmp(kind, "exit") || !strcmp(kind, "intent");
    v->policy_version = trade ? info->policy_version : e->research.trial[a][m].version[l];
    v->trial_id = trade ? info->trial_id : e->research.trial[a][m].id;
    v->expected_net_bps = info->expected_net_bps;
    v->cost_bps = info->cost_bps;
    v->exploration = info->exploration;
    const ExecutionMeta *meta = &e->policy.meta[a][l][m];
    v->policy_id = trade ? (meta->tracked ? meta->policy : 0) : e->policy.trial[a][m].candidate;
    v->entry_signal = meta->signal;
    v->volume_flow = meta->flow;
    v->persistent_pressure = meta->pressure;
  }
  snprintf(v->kind, sizeof(v->kind), "%s", kind);
  snprintf(v->reason, sizeof(v->reason), "%s", why);
  atomic_store_explicit(&q->head, n, memory_order_release);
}
bool event_pop(Event *v) {
  EventQueue *q = &runtime.events;
  unsigned t = atomic_load_explicit(&q->tail, memory_order_relaxed);
  if (t == atomic_load_explicit(&q->head, memory_order_acquire))
    return false;
  *v = q->items[t];
  atomic_store_explicit(&q->tail, (t + 1) % EVENTS, memory_order_release);
  return true;
}
double engine_unrealized(const Engine *e, int a, int l) {
  double p = 0;
  for (int m = 0; m < MARKETS; m++) {
    const Position *x = &e->agent[a].lane[l].pos[m];
    const Market *k = &e->market[m];
    if (x->side && k->mid > 0) {
      double out = (x->side > 0 ? k->bid : k->ask) * (1 - x->side * e->cfg.slip_bps / 10000);
      p += (out - x->entry) * x->qty * x->side - out * x->qty * e->cfg.fee_bps / 10000 - x->funding;
    }
  }
  return p;
}
static void mark(Engine *e) {
  research_mark(e);
  for (int a = 0; a < AGENTS; a++)
    for (int l = 0; l < LANES; l++) {
      Stats *s = &e->agent[a].lane[l].stats;
      double marked = s->net + engine_unrealized(e, a, l);
      s->peak = fmax(s->peak, marked);
      s->max_dd = fmax(s->max_dd, s->peak - marked);
    }
  double eq = e->cfg.capital;
  for (int a = 0; a < AGENTS; a++)
    eq += e->agent[a].lane[0].stats.net + engine_unrealized(e, a, 0);
  e->equity = eq;
  e->peak = fmax(eq, e->peak);
  e->max_dd = fmax(e->max_dd, e->peak - eq);
  if (e->peak - eq >= e->cfg.capital * e->cfg.drawdown_pct / 100) {
    if (!e->halted)
      engine_event(e, -1, 0, -1, "risk_stop", "Portfolio drawdown limit", 0, 0, 0, 0, 0);
    e->halted = true;
    snprintf(e->status, sizeof(e->status), "Drawdown stop: entries disabled");
  }
}
static void close_pos(Engine *e, int a, int l, int m, const char *why) {
  Lane *v = &e->agent[a].lane[l];
  Position *p = &v->pos[m];
  Market *k = &e->market[m];
  if (!p->side)
    return;
  double price = (p->side > 0 ? k->bid : k->ask) * (1 - p->side * e->cfg.slip_bps / 10000);
  double fee = price * p->qty * e->cfg.fee_bps / 10000,
         gross = (price - p->entry) * p->side * p->qty, net = gross - fee - p->fee - p->funding;
  PositionInfo *info = &e->research.position[a][l][m];
  Stats *stats[] = {&v->stats, &e->research.trial[a][m].stats[l]};
  for (int i = 0; i < (info->policy_version ? 2 : 1); i++) {
    Stats *s = stats[i];
    s->closed++;
    s->wins += net > 0;
    s->gross += gross;
    s->fees += fee;
    s->funding += p->funding;
    s->net += gross - fee - p->funding;
    s->sum_sq += net * net;
    s->win_sum += fmax(0, net);
    s->loss_sum += fmax(0, -net);
    s->eval_n++;
    s->eval_sum += net;
    s->eval_sq += net * net;
    s->peak = fmax(s->peak, s->net);
    s->max_dd = fmax(s->max_dd, s->peak - s->net);
  }
  research_close(e, a, l, m, net, p->entry * p->qty);
  policy_record_close(e, a, l, m, net, p->entry * p->qty, why);
  engine_event(e, a, l, m, "exit", why, p->side, price, p->qty, net, fee);
  *p = (Position){.last_close_ms = e->now_ms};
  memset(info, 0, sizeof(*info));
  memset(&e->policy.meta[a][l][m], 0, sizeof(ExecutionMeta));
}
void engine_close_all(Engine *e, const char *why) {
  for (int a = 0; a < AGENTS; a++)
    for (int l = 0; l < LANES; l++)
      for (int m = 0; m < MARKETS; m++) {
        Position *p = &e->agent[a].lane[l].pos[m];
        p->pending = 0;
        if (e->market[m].valid)
          close_pos(e, a, l, m, why);
      }
  mark(e);
}
static double exposure(const Engine *e) {
  double n = 0;
  for (int a = 0; a < AGENTS; a++)
    for (int m = 0; m < MARKETS; m++) {
      const Position *p = &e->agent[a].lane[0].pos[m];
      if (p->side)
        n += p->qty * e->market[m].mid;
      else if (p->pending)
        n += e->cfg.notional;
    }
  return n;
}
static void lane_step(Engine *e, int a, int l, int m, double signal) {
  Agent *ag = &e->agent[a];
  Lane *v = &ag->lane[l];
  Position *p = &v->pos[m];
  Market *k = &e->market[m];
  double spread = (k->ask - k->bid) / k->mid * 10000;
  const Config *c = &e->cfg;
  PositionInfo *info = &e->research.position[a][l][m];
  AssetTrial *trial = &e->research.trial[a][m];
  bool hard_stop = atomic_load(&runtime.storage_failed) ||
                   (e->halted && (l == 0 || atomic_load(&runtime.events.dropped) > 0));
  if (p->side) {
    if (l == 0)
      strcpy(ag->reason, "Managing open paper position");
    if (e->now_ms > p->accrued_ms) {
      double dt = (double)(e->now_ms - p->accrued_ms); /* Conservative cost floor if funding
                                                          unavailable; never invent credits. */
      double rate =
          (k->funding_ms && e->now_ms - k->funding_ms < 120000) ? k->funding * p->side : .0001;
      p->funding += p->qty * k->mid * rate * dt / 3600000;
      p->accrued_ms = e->now_ms;
    }
    double out = p->side > 0 ? k->bid : k->ask;
    double move = p->side * (out / p->entry - 1) * 10000;
    if (hard_stop)
      close_pos(e, a, l, m, "drawdown_or_storage_stop");
    else if (move <= -p->stop_bps)
      close_pos(e, a, l, m, "protective_stop");
    else if (move >= p->target_bps)
      close_pos(e, a, l, m, "profit_target");
    else if (e->now_ms - p->opened_ms >= policy_horizon(e, a, l, m))
      close_pos(e, a, l, m, "time_exit");
    else if (policy_lane(e, a, l, m) != 2 &&
             e->now_ms - p->opened_ms > (m == 2 ? 90000u : 180000u) && signal * p->side < -.65 &&
             move < -fmax(8, sqrt(k->variance) * 2))
      close_pos(e, a, l, m, "signal_reversal");
    return;
  }
  if (p->pending) {
    if (hard_stop || spread > c->max_spread_bps || !research_can_enter(e, a, l, m) ||
        (l==0 && info->exploration && budget_remaining(e,m)<=0)) {
      p->pending = 0;
      return;
    }
    if (e->now_ms < p->due_ms)
      return;
    int side = p->pending;
    double px = (side > 0 ? k->ask : k->bid) * (1 + side * c->slip_bps / 10000),
           qty = (info->notional > 0 ? info->notional : c->notional) / px;
    double avail = side > 0 ? k->ask_qty : k->bid_qty;
    qty = fmin(qty, avail * .1);
    if (qty * px < 25) {
      p->pending = 0;
      if (l == 0)
        ag->blocked_liquidity++;
      return;
    }
    double fee = px * qty * c->fee_bps / 10000;
    double vol = sqrt(k->variance);
    *p = (Position){.side = side,
                    .qty = qty,
                    .entry = px,
                    .fee = fee,
                    .opened_ms = e->now_ms,
                    .accrued_ms = e->now_ms,
                    .signal = signal,
                    .stop_bps = fmax(m == 2 ? 24 : 18, vol * (m == 0 ? 3 : 4)),
                    .target_bps = fmax(m == 2 ? 38 : 30, vol * (m == 0 ? 5 : 6))};
    if (policy_lane(e, a, l, m) == 2)
      p->target_bps *= 1.5;
    e->policy.last_entry_ms[l != 0] = e->now_ms;
    if (l==0 && info->exploration) budget_entry(e,m);
    v->stats.entries++;
    v->stats.fees += fee;
    v->stats.net -= fee;
    trial->stats[l].entries++;
    trial->stats[l].fees += fee;
    trial->stats[l].net -= fee;
    if (l == 0) {
      histogram_add(&e->research.fill_delay_ms, e->now_ms - info->intent_ms);
      e->research.next_explorer[m] = (a + 1) % AGENTS;
    }
    engine_event(e, a, l, m, "entry", "delayed_marketable_paper_fill", side, px, qty, -fee, fee);
    return;
  }
  if (hard_stop) {
    if (l == 0)
      ag->blocked_risk++;
    if (l == 0)
      strcpy(ag->reason, "Portfolio risk stop");
    return;
  }
  if (!research_can_enter(e, a, l, m)) {
    if (l == 0)
      snprintf(ag->reason, sizeof(ag->reason), "%s",
               trial->settling || !e->policy.trial[a][m].initialized ? "Settling asset trial" : "AI awaiting shadow validation");
    return;
  }
  if (k->samples < 10 || e->now_ms - k->start_ms < c->warmup_ms) {
    if (l == 0)
      ag->blocked_warmup++;
    if (l == 0)
      strcpy(ag->reason, "Market warmup");
    return;
  }
  if (spread > c->max_spread_bps) {
    if (l == 0)
      ag->blocked_spread++;
    if (l == 0)
      strcpy(ag->reason, "Spread too wide");
    return;
  }
  if (e->now_ms - p->last_close_ms < c->cooldown_ms) {
    if (l == 0)
      ag->blocked_cooldown++;
    if (l == 0)
      strcpy(ag->reason, "Post-exit cooldown");
    return;
  }
  if (fabs(signal) < trial->threshold[l]) {
    if (l == 0) {
      ag->blocked_signal++;
      snprintf(ag->reason, sizeof(ag->reason), "Signal %.2f below %s threshold %.2f", fabs(signal),
               symbols[m], trial->threshold[l]);
    }
    return;
  }
  bool exploration = false;
  double notional = l == 0 ? research_notional(e, a, m, signal, &exploration) : c->notional;
  if (notional < 25) {
    if (l == 0) {
      e->research.blocked_edge[a]++;
      strcpy(ag->reason, "Asset allowance spent; renews automatically, shadows continue");
    }
    return;
  }
  if (l == 0 && exploration && p->last_close_ms && e->now_ms - p->last_close_ms < 300000) {
    ag->blocked_cooldown++;
    strcpy(ag->reason, "Bounded exploration pacing");
    return;
  }
  if (l == 0 && e->research.selected_agent[m] != a) {
    e->research.blocked_allocation[a]++;
    snprintf(ag->reason, sizeof(ag->reason), "Portfolio allocation: one active agent per market");
    return;
  }
  if (l == 0 && exposure(e) + notional > fmax(0, e->equity)) {
    ag->blocked_risk++;
    if (l == 0)
      strcpy(ag->reason, "Gross exposure limit");
    return;
  }
  unsigned policy = policy_lane(e, a, l, m);
  e->policy.meta[a][l][m] = (ExecutionMeta){.policy = policy,
                                            .tracked = true,
                                            .signal = signal,
                                            .flow = e->policy.feature[m].volume_flow,
                                            .pressure = e->policy.feature[m].pressure};
  double expected, lower;
  unsigned samples;
  research_policy_edge(e,a,m,a==3?(l==1?1:0):policy,signal,&expected,&lower,&samples);
  *info = (PositionInfo){.policy_version = trial->version[l],
                         .trial_id = trial->id,
                         .intent_ms = e->now_ms,
                         .expected_net_bps = expected,
                         .cost_bps = 2 * c->fee_bps + 2 * c->slip_bps + spread +
                                     (double)policy_horizon(e, a, l, m) / 3600000,
                         .notional = notional,
                         .exploration = exploration};
  p->pending = signal > 0 ? 1 : -1;
  p->due_ms = e->now_ms + c->fill_delay_ms;
  if (l == 0)
    strcpy(ag->reason, "Paper order awaiting next quote");
  engine_event(e, a, l, m, "intent",
               exploration ? "bounded_exploration" : "calibrated_edge_or_shadow", p->pending,
               k->mid, notional / k->mid, 0, 0);
}
void engine_quote(Engine *e, int m, double bid, double ask, double bq, double aq, uint64_t source,
                  uint64_t recv) {
  uint64_t start = mono_ns();
  if (m < 0 || m >= MARKETS || !isfinite(bid) || !isfinite(ask) || !isfinite(bq) || !isfinite(aq) ||
      bid < 1e-8 || ask > 1e9 || bq > 1e12 || aq > 1e12 || ask <= bid || bq <= 0 || aq <= 0 ||
      recv < source || recv - source > 5000) {
    e->invalid++;
    return;
  }
  Market *k = &e->market[m];
  if (source < k->quote_ms) {
    e->duplicates++;
    return;
  }
  e->now_ms = recv;
  budget_advance(e);
  double mid = (bid + ask) * .5;
  if (!isfinite(mid)) {
    e->invalid++;
    return;
  }
  if (k->valid && k->recv_ms && recv >= k->recv_ms)
    histogram_add(&e->research.quote_interval_ms[m], recv - k->recv_ms);
  histogram_add(&e->research.source_age_ms[m], recv - source);
  if (k->recv_ms && recv >= k->recv_ms && recv - k->recv_ms > 5000) {
    memset(e->research.observations[m], 0, sizeof(e->research.observations[m]));
    for (int a = 0; a < AGENTS; a++)
      for (int l = 0; l < LANES; l++)
        e->agent[a].lane[l].pos[m].pending = 0;
  }
  double dt = k->recv_ms ? (double)(recv - k->recv_ms) : 0;
  if (recv < k->recv_ms) {
    e->invalid++;
    return;
  }
  if (!k->samples) {
    k->fast = k->slow = mid;
    k->start_ms = recv;
  } else {
    double ret = (mid / k->mid - 1) * 10000;
    double af = 1 - exp(-fmin(dt, 60000) / 5000), as = 1 - exp(-fmin(dt, 60000) / 60000);
    k->fast += af * (mid - k->fast);
    k->slow += as * (mid - k->slow);
    k->variance = .98 * k->variance + .02 * ret * ret;
    k->flow *= exp(-dt / 15000);
    k->impulse = ret;
  }
  k->bid = bid;
  k->ask = ask;
  k->bid_qty = bq;
  k->ask_qty = aq;
  k->mid = mid;
  k->pressure = (bq - aq) / (bq + aq);
  k->stretch = (mid / k->slow - 1) * 10000;
  k->quote_ms = source;
  k->recv_ms = recv;
  k->samples++;
  k->valid = true;
  e->ticks++;
  policy_quote(e, m);
  mark(e);
  for (int a = 0; a < AGENTS; a++)
    e->agent[a].last_signal[m] = engine_signal(e, a, 0, m);
  research_tick(e, m);
  for (int a = 0; a < AGENTS; a++)
    for (int l = 0; l < LANES; l++)
      lane_step(e, a, l, m, engine_signal(e, a, l, m));
  mark(e);
  uint64_t ns = mono_ns() - start;
  unsigned b = 0;
  for (uint64_t n = ns; n > 1 && b < LAT_BUCKETS - 1; n >>= 1)
    b++;
  e->latency[b]++;
  e->latency_total_ns += ns;
  if (ns > e->latency_max_ns)
    e->latency_max_ns = ns;
}
void engine_trade(Engine *e, int m, double qty, int side, uint64_t id, uint64_t at) {
  if (m < 0 || m >= MARKETS || !isfinite(qty) || qty <= 0 || (side != 1 && side != -1) ||
      at > e->now_ms + 5000)
    return;
  Market *k = &e->market[m];
  if (id <= k->trade_id) {
    e->duplicates++;
    return;
  }
  k->trade_id = id;
  k->flow = .85 * k->flow + .15 * side;
  policy_trade(e, m, qty, side, at);
}
void engine_disconnect(Engine *e) {
  memset(e->research.observations, 0, sizeof(e->research.observations));
  for (int m = 0; m < MARKETS; m++)
    memset(&e->policy.feature[m], 0, sizeof(AssetFeatures));
  e->connected = false;
  e->reconnects++;
  for (int m = 0; m < MARKETS; m++)
    e->market[m].valid = false;
  for (int a = 0; a < AGENTS; a++)
    for (int l = 0; l < LANES; l++)
      for (int m = 0; m < MARKETS; m++)
        e->agent[a].lane[l].pos[m].pending = 0;
  snprintf(e->status, sizeof(e->status), "Disconnected; waiting for fresh quotes");
}
void engine_maintenance(Engine *e, uint64_t now) {
  e->now_ms = now;
  if (atomic_load(&runtime.storage_failed)) {
    e->halted = true;
    strcpy(e->status, "Storage failure: entries stopped");
  }
  for (int m = 0; m < MARKETS; m++)
    if (e->market[m].valid && now - e->market[m].recv_ms > 5000) {
      e->market[m].valid = false;
      for (int a = 0; a < AGENTS; a++) {
        e->agent[a].blocked_stale++;
        for (int l = 0; l < LANES; l++)
          e->agent[a].lane[l].pos[m].pending = 0;
      }
    }
  research_maintenance(e);
}
