#include "flux.h"
#include <math.h>
#include <string.h>

const char *policy_name(unsigned id) {
  return id == 1   ? "Volume and persistent liquidity"
         : id == 2 ? "Volume with patient exits"
                   : "Local baseline";
}
void policy_init(Engine *e) {
  memset(&e->policy, 0, sizeof(e->policy));
  e->policy.started_ms = e->now_ms;
  for (int a = 0; a < AGENTS; a++)
    for (int m = 0; m < MARKETS; m++)
      e->policy.trial[a][m].candidate = 1;
}
void policy_trade(Engine *e, int m, double qty, int side, uint64_t at) {
  AssetFeatures *f = &e->policy.feature[m];
  if (at < f->trade_ms || !isfinite(qty) || qty <= 0 || qty > 1e12)
    return;
  double dt = f->trade_ms ? (double)(at - f->trade_ms) : 0;
  double fast = exp(-dt / 15000), slow = exp(-dt / 60000);
  f->signed_fast = f->signed_fast * fast + side * qty;
  f->total_fast = f->total_fast * fast + qty;
  f->signed_slow = f->signed_slow * slow + side * qty;
  f->total_slow = f->total_slow * slow + qty;
  f->trade_ms = at;
}
void policy_quote(Engine *e, int m) {
  AssetFeatures *f = &e->policy.feature[m];
  const Market *k = &e->market[m];
  double dt = f->quote_ms && e->now_ms >= f->quote_ms ? e->now_ms - f->quote_ms : 0;
  if (!f->quote_ms || dt > 5000) {
    f->pressure = 0;
    f->quotes = 0;
  } else
    f->pressure += (1 - exp(-dt / 10000)) * (k->pressure - f->pressure);
  double age = f->trade_ms && e->now_ms >= f->trade_ms ? e->now_ms - f->trade_ms : 1e9;
  f->volume_flow = f->total_fast > 1e-12 ? f->signed_fast / f->total_fast * exp(-age / 15000) : 0;
  f->slow_flow = f->total_slow > 1e-12 ? f->signed_slow / f->total_slow * exp(-age / 60000) : 0;
  f->quote_ms = e->now_ms;
  f->quotes++;
}
unsigned policy_lane(const Engine *e, int a, int l, int m) {
  const ExecutionMeta *meta = &e->policy.meta[a][l][m];
  const Position *p = &e->agent[a].lane[l].pos[m];
  if (p->side || p->pending)
    return meta->tracked ? meta->policy : 0;
  const PolicyTrial *t = &e->policy.trial[a][m];
  return a == 3 || !t->initialized ? 0 : l == 1 ? t->candidate : t->incumbent;
}
double policy_signal(const Engine *e, int a, int m, unsigned policy) {
  const Market *k = &e->market[m];
  if (!k->valid || k->mid <= 0 || a < 0 || a >= 3)
    return 0;
  const AssetFeatures *f = &e->policy.feature[m];
  double vol = fmax(1, sqrt(k->variance)), trend = (k->fast - k->slow) / k->mid * 10000;
  double flow = policy ? f->volume_flow : k->flow;
  double pressure = policy ? f->pressure : k->pressure;
  double exhaustion = policy ? f->volume_flow - f->slow_flow : 0;
  if (policy && f->quotes < 10)
    return 0;
  if (m == 0) {
    if (a == 0)
      return tanh(trend / (vol * (policy ? 3 : 2.5)) + flow * (policy ? .9 : .45) +
                  pressure * (policy ? .4 : .15));
    if (a == 1)
      return tanh(pressure * 1.1 + flow * (policy ? .9 : .5) - trend / (vol * 10));
    return tanh(-k->stretch / (vol * (policy ? 5 : 4)) * (policy ? 1 - fabs(flow) * .7 : 1) +
                pressure * .3 + exhaustion * .3);
  }
  if (m == 1) {
    /* ETH uses only ETH. No BTC residual, foreign quotes, or cross-asset calibration. */
    if (a == 0)
      return tanh(trend / (vol * 2.2) + flow * (policy ? .65 : .3) + (policy ? pressure * .2 : 0));
    if (a == 1)
      return tanh(pressure * .8 + flow * .8 - trend / (vol * 9));
    return tanh(-k->stretch / (vol * 4.5) * (policy ? 1 - fabs(flow) * .6 : 1) + pressure * .2 +
                exhaustion * .35);
  }
  if (a == 0)
    return tanh(trend / (vol * 3.5) + flow * (policy ? .95 : .7));
  if (a == 1)
    return tanh(pressure * .7 + flow * 1.1 - k->impulse / (vol * 4));
  return tanh(-k->stretch / (vol * 5) * (1 - fabs(flow) * .7) + pressure * .4 +
              exhaustion * (policy ? .65 : 0));
}
double engine_signal(const Engine *e, int a, int l, int m) {
  if (a < 3)
    return policy_signal(e, a, m, policy_lane(e, a, l, m));
  const AiTrial *ai = &e->research.ai[m];
  if ((l == 0 && ai->valid_until_ms <= e->now_ms) || (l > 0 && !ai->active))
    return 0;
  const double *weights = l == 0 ? e->ai_weights[m] : l == 1 ? ai->candidate : ai->control;
  double result = 0;
  for (int i = 0; i < 3; i++)
    result += weights[i] * policy_signal(e, i, m, e->policy.ai_basis[m][l][i]);
  return fmax(-1, fmin(1, result));
}
uint64_t policy_horizon(const Engine *e, int a, int l, int m) {
  uint64_t base = engine_horizon(e, m);
  return policy_lane(e, a, l, m) == 2 ? base * 3 / 2 : base;
}
static void add_sample(EdgeBucket *b, double value) {
  if (b->count == EDGE_WINDOW) {
    double old = b->values[b->next];
    b->sum -= old;
    b->sum_sq -= old * old;
  } else
    b->count++;
  b->values[b->next] = value;
  b->next = (b->next + 1) % EDGE_WINDOW;
  b->sum += value;
  b->sum_sq += value * value;
}
void policy_record_close(Engine *e, int a, int l, int m, double net, double notional,
                         const char *reason) {
  const ExecutionMeta *meta = &e->policy.meta[a][l][m];
  const Position *p = &e->agent[a].lane[l].pos[m];
  /* Calibration comes from sequential shadow fills, not overlapping champion copies,
     forced replay liquidation, storage stops, or legacy positions. */
  if (!meta->tracked || !notional || l == 0 || meta->policy >= POLICIES ||
      (strcmp(reason, "protective_stop") && strcmp(reason, "profit_target") &&
       strcmp(reason, "time_exit") && strcmp(reason, "signal_reversal")))
    return;
  ExecutionCalibration *c = &e->policy.calibration[m][a][a == 3 ? (l == 1 ? 1 : 0) : meta->policy];
  if (p->opened_ms <= c->last_exit_ms)
    return;
  c->last_entry_ms = p->opened_ms;
  c->last_exit_ms = e->now_ms;
  double value = net / notional * 10000;
  unsigned strength = fabs(meta->signal) < .5 ? 0 : fabs(meta->signal) < .8 ? 1 : 2;
  add_sample(&c->all, value);
  add_sample(&c->bucket[meta->signal > 0][strength], value);
}
