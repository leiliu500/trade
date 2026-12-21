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
  if (!e->policy.trial[a][m].initialized || e->research.trial[a][m].settling)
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
bool research_stage_ai_asset(Engine *e, const double weights[3], int m, uint64_t at) {
  if (m < 0 || m >= MARKETS || at > e->now_ms || e->now_ms - at > 1200000 ||
      e->research.ai[m].active || !asset_flat(e, 3, m) || !e->policy.trial[3][m].initialized)
    return false;
  double sum = 0;
  for (int i = 0; i < 3; i++) {
    if (!isfinite(weights[i]) || weights[i] < 0 || weights[i] > 1)
      return false;
    sum += weights[i];
  }
  if (fabs(sum - 1) > .001)
    return false;
  AiTrial *ai = &e->research.ai[m];
  AssetTrial *t = &e->research.trial[3][m];
  memcpy(ai->candidate, weights, sizeof(ai->candidate));
  sum = e->ai_weights[m][0] + e->ai_weights[m][1] + e->ai_weights[m][2];
  const double fallback[] = {.45, .30, .25};
  memcpy(ai->control, fabs(sum - 1) < .001 ? e->ai_weights[m] : fallback, sizeof(ai->control));
  ai->active = true;
  ai->expires_ms = e->now_ms + AI_TRIAL_TTL_MS;
  t->threshold[1] = t->threshold[2] = t->threshold[0];
  reset_trial(e, 3, m);
  e->policy.trial[3][m].phase = 0;
  memset(&e->policy.calibration[m][3][1], 0, sizeof(ExecutionCalibration));
  for (int i = 0; i < 3; i++) {
    e->policy.ai_basis[m][1][i] = e->policy.trial[i][m].incumbent;
    e->policy.ai_basis[m][2][i] = e->policy.ai_basis[m][0][i];
  }
  engine_event(e, 3, 1, m, "ai_candidate",
               "Independent asset AI proposal staged against frozen control", 0, 0, 0, 0, 0);
  e->research.staged_ai++;
  return true;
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
  for (int m = 0; m < MARKETS; m++)
    if (!research_stage_ai_asset(e, weights[m], m, at))
      return false;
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
  if (l == 0 && info->exploration) {
    e->research.exploration_losses += fmax(0, -net);
    budget_close(e,m,net);
  }
  PolicyTrial *policy = &e->policy.trial[a][m];
  if (a < 3 && l == 0 && policy->incumbent && e->policy.meta[a][l][m].tracked &&
      e->policy.meta[a][l][m].policy == policy->incumbent && notional > 0) {
    policy->incumbent_outcomes.n++;
    policy->incumbent_outcomes.net += net;
    policy->incumbent_outcomes.bps += net / notional * 10000;
  }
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
  if (v->n < 30 || v->net <= 0 || v->max_dd > e->cfg.capital * .005 || (base->n && base->n < 10))
    return false;
  double mean = average(v), variance = fmax(0, (v->bps_sq - v->n * mean * mean) / (v->n - 1));
  double control = average(base),
         control_variance =
             base->n > 1
                 ? fmax(0, (base->bps_sq - base->n * control * control) / (base->n - 1)) / base->n
                 : 0;
  return mean - 2 * sqrt(variance / v->n + control_variance) > fmax(2, control + 2);
}
void research_maintenance(Engine *e) {
  budget_advance(e);
  for (int a = 0; a < AGENTS; a++)
    for (int m = 0; m < MARKETS; m++) {
      AssetTrial *t = &e->research.trial[a][m];
      PolicyTrial *p = &e->policy.trial[a][m];
      if (!p->initialized) {
        if (!asset_flat(e, a, m))
          continue;
        p->initialized = true;
        t->threshold[1] = t->threshold[2] = t->threshold[0];
        reset_trial(e, a, m);
      }
      bool ai = a == 3;
      if (!ai && p->incumbent &&
          (p->incumbent_outcomes.net < -e->cfg.capital * .002 ||
           (p->incumbent_outcomes.n >= 30 && average(&p->incumbent_outcomes) < -2))) {
        t->settling = true;
        if (!asset_flat(e, a, m))
          continue;
        p->incumbent = p->previous_incumbent;
        p->previous_incumbent = 0;
        p->candidate = p->incumbent == 1 ? 2 : 1;
        p->phase = 0;
        memset(&p->incumbent_outcomes, 0, sizeof(p->incumbent_outcomes));
        memset(&e->policy.calibration[m][a][p->candidate], 0, sizeof(ExecutionCalibration));
        e->rollbacks++;
        engine_event(e, a, 0, m, "rollback",
                     "Promoted asset policy exceeded its champion execution-loss limit", 0, 0, 0, 0,
                     0);
        reset_trial(e, a, m);
        continue;
      }
      if (ai && !e->research.ai[m].active)
        continue;
      bool expired = ai ? e->now_ms >= e->research.ai[m].expires_ms
                        : e->now_ms >= t->started_ms && e->now_ms - t->started_ms >= 172800000;
      bool enough = e->now_ms >= t->started_ms && e->now_ms - t->started_ms >= 3600000 &&
                    t->eval[1].n >= 30 && (t->eval[2].n >= 10 || !t->eval[2].n);
      if (!enough && !expired)
        continue;
      t->settling = true;
      if (!asset_flat(e, a, m))
        continue;
      bool qualifies = !expired && better(e, &t->eval[1], &t->eval[2]);
      if (qualifies && p->phase == 0) {
        p->discovery_candidate = t->eval[1];
        p->discovery_control = t->eval[2];
        p->phase = 1;
        engine_event(e, a, 1, m, "validation_started",
                     "Candidate advanced to a separate prospective validation window", 0, 0, 0,
                     t->eval[1].net, 0);
        reset_trial(e, a, m);
        continue;
      }
      if (qualifies && p->phase == 1) {
        if (ai) {
          memcpy(e->ai_weights[m], e->research.ai[m].candidate, sizeof(e->ai_weights[m]));
          memcpy(e->policy.ai_basis[m][0], e->policy.ai_basis[m][1],
                 sizeof(e->policy.ai_basis[m][0]));
          e->policy.calibration[m][3][0] = e->policy.calibration[m][3][1];
          e->research.ai[m].valid_until_ms = e->now_ms + AI_TRIAL_TTL_MS;
          e->ai_expires_ms = e->research.ai[m].valid_until_ms;
          e->ai_revision++;
        } else {
          p->previous_incumbent = p->incumbent;
          p->incumbent = p->candidate;
          memset(&p->incumbent_outcomes, 0, sizeof(p->incumbent_outcomes));
          p->promoted[p->candidate]++;
        }
        e->promotions++;
        engine_event(e, a, 1, m, ai ? "ai_promotion" : "promotion",
                     "Candidate passed discovery and separate cost-adjusted execution validation",
                     0, 0, 0, t->eval[1].net, 0);
      } else {
        p->rejected[p->candidate]++;
        if (ai)
          e->research.rejected_ai++;
        engine_event(e, a, 1, m, ai ? "ai_rejected" : "trial_complete",
                     expired ? "Trial expired; incumbent retained"
                             : "Candidate failed positive net execution validation",
                     0, 0, 0, t->eval[1].net, 0);
      }
      if (ai)
        e->research.ai[m].active = false;
      else {
        p->candidate = p->candidate == 1 ? 2 : 1;
        if (p->candidate == p->incumbent)
          p->candidate = p->incumbent == 1 ? 2 : 1;
        memset(&e->policy.calibration[m][a][p->candidate], 0, sizeof(ExecutionCalibration));
      }
      p->phase = 0;
      t->threshold[1] = t->threshold[2] = t->threshold[0];
      snprintf(e->learning, sizeof(e->learning),
               "Evaluated %s / %s; actual execution evidence retained", agent_names[a], symbols[m]);
      reset_trial(e, a, m);
    }
}
bool research_policy_edge(const Engine *e, int a, int m, unsigned policy, double signal, double *mean, double *lower,
                   unsigned *samples) {
  const ExecutionCalibration *c = &e->policy.calibration[m][a][policy];
  const EdgeBucket *specific = &c->bucket[signal > 0][strength(signal)];
  const EdgeBucket *b = specific->count >= 30 ? specific : &c->all;
  *samples = b->count;
  *mean = b->count ? b->sum / b->count : 0;
  *lower = *mean;
  if (b->count > 1) {
    double variance = fmax(0, (b->sum_sq - b->sum * b->sum / b->count) / (b->count - 1));
    *lower = *mean - 2 * sqrt(variance / b->count);
  }
  return b->count >= 30 && c->last_exit_ms <= e->now_ms && e->now_ms - c->last_exit_ms <= 86400000;
}
bool research_edge(const Engine *e, int a, int m, double signal, double *mean, double *lower, unsigned *samples) {
  return research_policy_edge(e,a,m,a==3?0:e->policy.trial[a][m].incumbent,signal,mean,lower,samples);
}
double research_notional(const Engine *e, int a, int m, double signal, bool *exploration) {
  double mean, lower;
  unsigned samples;
  bool calibrated = research_edge(e, a, m, signal, &mean, &lower, &samples);
  *exploration = !calibrated || lower <= 2;
  if (!*exploration)
    return e->cfg.notional;
  if (budget_remaining(e,m) <= 0)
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
