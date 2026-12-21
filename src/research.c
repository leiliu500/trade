#include "flux.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

uint64_t engine_horizon(const Engine *e, int m) {
  return m == 0 ? e->cfg.max_hold_ms : m == 1 ? e->cfg.max_hold_ms * 2 / 3 : e->cfg.max_hold_ms / 3;
}
void histogram_add(Histogram *h, uint64_t value) {
  unsigned bucket = 0;
  for (uint64_t v = value; v > 1 && bucket < LAT_BUCKETS - 1; v >>= 1)
    bucket++;
  h->buckets[bucket]++;
  h->n++;
  h->total += value;
  if (value > h->max)
    h->max = value;
}
uint64_t histogram_percentile(const Histogram *h, unsigned percent) {
  if (!h->n)
    return 0;
  uint64_t count = 0, target = (h->n * percent + 99) / 100;
  for (int i = 0; i < LAT_BUCKETS; i++) {
    count += h->buckets[i];
    if (count >= target)
      return 1ULL << (i + 1);
  }
  return h->max;
}
static unsigned strength(double signal) {
  return fabs(signal) < .5 ? 0 : fabs(signal) < .8 ? 1 : 2;
}
static bool asset_flat(const Engine *e, int a, int m) {
  for (int l = 0; l < LANES; l++) {
    const Position *p = &e->agent[a].lane[l].pos[m];
    if (p->side || p->pending)
      return false;
  }
  return true;
}
static void reset_trial(Engine *e, int a, int m) {
  AssetTrial *t = &e->research.trial[a][m];
  memset(t->eval, 0, sizeof(t->eval));
  t->started_ms = e->now_ms;
  t->settling = false;
  t->id = ++e->research.next_version;
  for (int l = 0; l < LANES; l++)
    t->version[l] = ++e->research.next_version;
}
void research_init(Engine *e) {
  memset(&e->research, 0, sizeof(e->research));
  e->research.started_ms = e->now_ms;
  for (int m = 0; m < MARKETS; m++)
    e->research.selected_agent[m] = -1;
  for (int a = 0; a < AGENTS; a++)
    for (int m = 0; m < MARKETS; m++) {
      AssetTrial *t = &e->research.trial[a][m];
      for (int l = 0; l < LANES; l++)
        t->threshold[l] = e->agent[a].lane[l].threshold;
      reset_trial(e, a, m);
    }
}
bool research_can_enter(const Engine *e, int a, int l, int m) {
  if (e->research.trial[a][m].settling)
    return false;
  if (a != 3)
    return true;
  return l == 0 ? e->research.ai[m].valid_until_ms > e->now_ms
                : e->research.ai[m].active && e->research.ai[m].expires_ms > e->now_ms;
}
bool research_ai_busy(const Engine *e) {
  for (int m = 0; m < MARKETS; m++)
    if (e->research.ai[m].active)
      return true;
  return false;
}
bool research_stage_ai(Engine *e, double weights[MARKETS][3], uint64_t at) {
  if (at > e->now_ms || e->now_ms - at > 1200000 || research_ai_busy(e))
    return false;
  for (int m = 0; m < MARKETS; m++) {
    double sum = 0;
    for (int i = 0; i < 3; i++) {
      if (!isfinite(weights[m][i]) || weights[m][i] < 0 || weights[m][i] > 1)
        return false;
      sum += weights[m][i];
    }
    if (fabs(sum - 1) > .001 || !asset_flat(e, 3, m))
      return false;
  }
  for (int m = 0; m < MARKETS; m++) {
    AiTrial *ai = &e->research.ai[m];
    AssetTrial *t = &e->research.trial[3][m];
    memcpy(ai->candidate, weights[m], sizeof(ai->candidate));
    double sum = e->ai_weights[m][0] + e->ai_weights[m][1] + e->ai_weights[m][2];
    const double fallback[] = {.45, .30, .25};
    memcpy(ai->control, fabs(sum - 1) < .001 ? e->ai_weights[m] : fallback, sizeof(ai->control));
    ai->active = true;
    ai->expires_ms = e->now_ms + AI_TRIAL_TTL_MS;
    t->threshold[1] = t->threshold[2] = t->threshold[0];
    reset_trial(e, 3, m);
    engine_event(e, 3, 1, m, "ai_candidate",
                 "Bounded AI proposal staged against frozen shadow control", 0, 0, 0, 0, 0);
  }
  e->research.staged_ai++;
  return true;
}
static double open_mark(const Engine *e, int a, int l, int m) {
  const Position *p = &e->agent[a].lane[l].pos[m];
  const Market *k = &e->market[m];
  if (!p->side || !k->mid)
    return 0;
  double exit = (p->side > 0 ? k->bid : k->ask) * (1 - p->side * e->cfg.slip_bps / 10000);
  return (exit - p->entry) * p->side * p->qty - p->fee - exit * p->qty * e->cfg.fee_bps / 10000 -
         p->funding;
}
void research_mark(Engine *e) {
  for (int a = 0; a < AGENTS; a++)
    for (int m = 0; m < MARKETS; m++)
      for (int l = 0; l < LANES; l++) {
        AssetTrial *t = &e->research.trial[a][m];
        Evaluation *v = &t->eval[l];
        double marked = v->net;
        if (e->research.position[a][l][m].trial_id == t->id)
          marked += open_mark(e, a, l, m);
        v->peak = fmax(v->peak, marked);
        v->max_dd = fmax(v->max_dd, v->peak - marked);
      }
}
void research_close(Engine *e, int a, int l, int m, double net, double notional) {
  PositionInfo *info = &e->research.position[a][l][m];
  AssetTrial *t = &e->research.trial[a][m];
  if (l == 0 && info->exploration)
    e->research.exploration_losses += fmax(0, -net);
  if (info->trial_id == t->id && info->policy_version && notional > 0) {
    Evaluation *v = &t->eval[l];
    double bps = net / notional * 10000;
    v->n++;
    v->net += net;
    v->bps += bps;
    v->bps_sq += bps * bps;
    v->peak = fmax(v->peak, v->net);
    v->max_dd = fmax(v->max_dd, v->peak - v->net);
  }
}
static double average(const Evaluation *v) { return v->n ? v->bps / v->n : 0; }
static bool better(const Engine *e, const Evaluation *v, const Evaluation *base) {
  if (v->n < 30 || v->net <= 0 || v->max_dd > e->cfg.capital * .005)
    return false;
  double mean = average(v), variance = fmax(0, (v->bps_sq - v->n * mean * mean) / (v->n - 1));
  return mean - 2 * sqrt(variance / v->n) > fmax(0, average(base));
}
void research_maintenance(Engine *e) {
  for (int a = 0; a < AGENTS; a++)
    for (int m = 0; m < MARKETS; m++) {
      AssetTrial *t = &e->research.trial[a][m];
      bool ai = a == 3,
           expired = ai && e->research.ai[m].active && e->now_ms >= e->research.ai[m].expires_ms;
      if (ai && !e->research.ai[m].active)
        continue;
      bool enough = e->now_ms >= t->started_ms && e->now_ms - t->started_ms >= 3600000 &&
                    (ai ? t->eval[1].n >= 30 : (t->eval[1].n >= 30 || t->eval[2].n >= 30));
      if (!enough && !expired)
        continue;
      t->settling = true;
      if (!asset_flat(e, a, m))
        continue;
      if (ai) {
        if (!expired && better(e, &t->eval[1], &t->eval[2])) {
          memcpy(e->ai_weights[m], e->research.ai[m].candidate, sizeof(e->ai_weights[m]));
          e->research.ai[m].valid_until_ms = e->now_ms + AI_TRIAL_TTL_MS;
          memset(e->research.edge[m][3], 0, sizeof(e->research.edge[m][3]));
          e->ai_expires_ms = e->research.ai[m].valid_until_ms;
          e->ai_revision++;
          e->promotions++;
          engine_event(e, a, 1, m, "ai_promotion",
                       "Positive prospective candidate beat frozen control after costs", 0, 0, 0,
                       t->eval[1].net, 0);
        } else {
          e->research.rejected_ai++;
          engine_event(e, a, 1, m, "ai_rejected",
                       expired ? "AI trial expired before qualifying"
                               : "AI trial did not establish positive net edge",
                       0, 0, 0, t->eval[1].net, 0);
        }
        e->research.ai[m].active = false;
      } else {
        int best = 0;
        for (int l = 1; l < LANES; l++)
          if (better(e, &t->eval[l], &t->eval[best]))
            best = l;
        if (best) {
          t->threshold[0] = t->threshold[best];
          e->promotions++;
          engine_event(e, a, best, m, "promotion",
                       "Asset-specific threshold passed prospective cost-adjusted trial", 0, 0, 0,
                       t->eval[best].net, 0);
        } else if (t->eval[0].net < -e->cfg.capital * .002 && fabs(t->threshold[0] - .26) > .001) {
          t->threshold[0] = .26;
          e->rollbacks++;
          engine_event(e, a, 0, m, "rollback", "Asset policy exceeded its evaluation loss budget",
                       0, 0, 0, t->eval[0].net, 0);
        } else
          engine_event(e, a, 0, m, "trial_complete", "No candidate qualified; incumbent retained",
                       0, 0, 0, t->eval[0].net, 0);
        t->threshold[1] = fmax(.12, t->threshold[0] - .08);
        t->threshold[2] = fmin(.5, t->threshold[0] + .08);
      }
      snprintf(e->learning, sizeof(e->learning),
               "Evaluated %s / %s; window statistics reset, history retained", agent_names[a],
               symbols[m]);
      reset_trial(e, a, m);
    }
}
bool research_edge(const Engine *e, int a, int m, double signal, double *mean, double *lower,
                   unsigned *samples) {
  const EdgeBucket *b = &e->research.edge[m][a][signal > 0 ? 1 : 0][strength(signal)];
  *samples = b->count;
  *mean = b->count ? b->sum / b->count : 0;
  *lower = *mean;
  if (b->count > 1) {
    double variance = fmax(0, (b->sum_sq - b->sum * b->sum / b->count) / (b->count - 1));
    *lower = *mean - sqrt(variance / b->count);
  }
  return b->count >= 30;
}
double research_notional(const Engine *e, int a, int m, double signal, bool *exploration) {
  double mean, lower;
  unsigned samples;
  bool calibrated = research_edge(e, a, m, signal, &mean, &lower, &samples);
  *exploration = !calibrated || lower <= 0;
  if (!*exploration)
    return e->cfg.notional;
  if (e->research.exploration_losses >= e->cfg.capital * .0025)
    return 0;
  return fmin(e->cfg.notional, e->cfg.capital * .005);
}
void research_tick(Engine *e, int m) {
  Research *r = &e->research;
  r->selected_agent[m] = -1;
  for (int a = 0; a < AGENTS; a++) {
    const Position *p = &e->agent[a].lane[0].pos[m];
    if (p->side || p->pending)
      return; /* Let legacy overlapping positions settle too. */
  }
  double best = -1e30;
  for (int step = 0; step < AGENTS; step++) {
    int a = (r->next_explorer[m] + step) % AGENTS;
    const Position *p = &e->agent[a].lane[0].pos[m];
    double signal = e->agent[a].last_signal[m];
    if (!research_can_enter(e, a, 0, m) || e->now_ms - p->last_close_ms < e->cfg.cooldown_ms)
      continue;
    if (fabs(signal) < r->trial[a][m].threshold[0])
      continue;
    bool exploration;
    double size = research_notional(e, a, m, signal, &exploration);
    if (size < 25 || (exploration && p->last_close_ms && e->now_ms - p->last_close_ms < 300000))
      continue;
    double mean, lower;
    unsigned samples;
    research_edge(e, a, m, signal, &mean, &lower, &samples);
    /* Prefer demonstrated edge; rotate uncalibrated opportunities without forcing weak signals. */
    double score = exploration ? -(double)step : 1000 + lower;
    if (score > best) {
      best = score;
      r->selected_agent[m] = a;
    }
  }
}
void research_observe(Engine *e, int m) {
  Research *r = &e->research;
  Market *k = &e->market[m];
  uint64_t horizon = engine_horizon(e, m);
  for (int i = 0; i < OBSERVATIONS; i++) {
    Observation *o = &r->observations[m][i];
    if (!o->start_ms || e->now_ms < o->due_ms)
      continue;
    if (e->now_ms - o->due_ms <= 5000)
      for (int a = 0; a < AGENTS; a++) {
        if (!o->version[a] || fabs(o->signal[a]) < .12)
          continue;
        if (a == 3 && o->version[a] != r->trial[a][m].version[0])
          continue;
        EdgeBucket *b = &r->edge[m][a][o->signal[a] > 0 ? 1 : 0][strength(o->signal[a])];
        if (b->last_observation_ms && (o->start_ms <= b->last_observation_ms ||
                                       o->start_ms - b->last_observation_ms < horizon))
          continue;
        int side = o->signal[a] > 0 ? 1 : -1;
        double entry = (side > 0 ? o->ask : o->bid) * (1 + side * e->cfg.slip_bps / 10000);
        double exit = (side > 0 ? k->bid : k->ask) * (1 - side * e->cfg.slip_bps / 10000);
        double net =
            (side * (exit - entry) - e->cfg.fee_bps / 10000 * (entry + exit)) / entry * 10000;
        net -= (double)horizon / 3600000; /* Conservative 1 bps/hour funding debit. */
        if (b->count == EDGE_WINDOW) {
          double old = b->values[b->next];
          b->sum -= old;
          b->sum_sq -= old * old;
        } else
          b->count++;
        b->values[b->next] = net;
        b->next = (b->next + 1) % EDGE_WINDOW;
        b->sum += net;
        b->sum_sq += net * net;
        b->last_observation_ms = o->start_ms;
      }
    memset(o, 0, sizeof(*o));
  }
  if (r->last_observation_ms[m] && e->now_ms - r->last_observation_ms[m] < 30000)
    return;
  for (int i = 0; i < OBSERVATIONS; i++)
    if (!r->observations[m][i].start_ms) {
      Observation *o = &r->observations[m][i];
      o->start_ms = e->now_ms;
      o->due_ms = e->now_ms + horizon;
      o->bid = k->bid;
      o->ask = k->ask;
      for (int a = 0; a < AGENTS; a++) {
        o->signal[a] = e->agent[a].last_signal[m];
        o->version[a] = a == 3 && !research_can_enter(e, a, 0, m) ? 0 : r->trial[a][m].version[0];
      }
      r->last_observation_ms[m] = e->now_ms;
      break;
    }
}
