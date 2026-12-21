#include "flux.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define NUM(o, k, v) json_object_object_add(o, k, json_object_new_double((double)(v)))
#define INT(o, k, v) json_object_object_add(o, k, json_object_new_int64((int64_t)(v)))
#define STR(o, k, v) json_object_object_add(o, k, json_object_new_string(v))
#define BOOL(o, k, v) json_object_object_add(o, k, json_object_new_boolean(v))
static double number(json_object *o, const char *k, double d) {
  json_object *v;
  if (!json_object_object_get_ex(o, k, &v))
    return d;
  if (!json_object_is_type(v, json_type_double) && !json_object_is_type(v, json_type_int))
    return NAN;
  return json_object_get_double(v);
}
bool config_load(Config *c, const char *path) {
  json_object *o = json_object_from_file(path);
  if (!o)
    return false;
  Config t = *c;
  t.capital = number(o, "capital", c->capital);
  t.notional = number(o, "notional", c->notional);
  t.fee_bps = number(o, "fee_bps", c->fee_bps);
  t.slip_bps = number(o, "slip_bps", c->slip_bps);
  t.max_spread_bps = number(o, "max_spread_bps", c->max_spread_bps);
  t.drawdown_pct = number(o, "drawdown_pct", c->drawdown_pct);
  bool ok = isfinite(t.capital) && t.capital >= 100 && t.capital <= 1e8 && isfinite(t.notional) &&
            t.notional >= 10 && t.notional <= t.capital / 12 && isfinite(t.fee_bps) &&
            t.fee_bps >= 0 && t.fee_bps <= 100 && isfinite(t.slip_bps) && t.slip_bps >= 0 &&
            t.slip_bps <= 100 && isfinite(t.max_spread_bps) && t.max_spread_bps > 0 &&
            t.max_spread_bps <= 100 && isfinite(t.drawdown_pct) && t.drawdown_pct > 0 &&
            t.drawdown_pct <= 5;
  json_object_put(o);
  if (ok)
    *c = t;
  return ok;
}
static json_object *stats_json(const Stats *s) {
  json_object *o = json_object_new_object();
  NUM(o, "entries", s->entries);
  NUM(o, "closed", s->closed);
  NUM(o, "wins", s->wins);
  NUM(o, "net", s->net);
  NUM(o, "gross", s->gross);
  NUM(o, "fees", s->fees);
  NUM(o, "funding", s->funding);
  NUM(o, "max_drawdown", s->max_dd);
  NUM(o, "eval_trades", s->eval_n);
  NUM(o, "eval_net", s->eval_sum);
  NUM(o, "win_rate", s->closed ? (double)s->wins / s->closed : 0);
  if (s->loss_sum > 0)
    NUM(o, "profit_factor", s->win_sum / s->loss_sum);
  else
    json_object_object_add(o, "profit_factor", NULL);
  return o;
}
json_object *event_json(const Event *v) {
  json_object *o = json_object_new_object();
  INT(o, "at_ms", v->at_ms);
  STR(o, "symbol", v->market >= 0 ? symbols[v->market] : "portfolio");
  STR(o, "agent", v->agent >= 0 ? agent_names[v->agent] : "Risk guardian");
  INT(o, "lane", v->lane);
  STR(o, "kind", v->kind);
  STR(o, "reason", v->reason);
  INT(o, "side", v->side);
  NUM(o, "price", v->price);
  NUM(o, "qty", v->qty);
  NUM(o, "net", v->net);
  NUM(o, "fee", v->fee);
  INT(o, "policy_version", v->policy_version);
  INT(o, "trial_id", v->trial_id);
  NUM(o, "estimated_net_bps", v->expected_net_bps);
  NUM(o, "estimated_cost_bps", v->cost_bps);
  BOOL(o, "exploration", v->exploration);
  INT(o, "policy_id", v->policy_id);
  NUM(o, "entry_signal", v->entry_signal);
  NUM(o, "volume_flow", v->volume_flow);
  NUM(o, "persistent_pressure", v->persistent_pressure);
  return o;
}
json_object *engine_json(const Engine *e) {
  json_object *o = json_object_new_object(), *markets = json_object_new_array(),
              *agents = json_object_new_array(), *positions = json_object_new_array();
  INT(o, "schema_version", STATE_VERSION);
  INT(o, "policy_started_ms", e->policy.started_ms);
  INT(o, "last_champion_entry_ms", e->policy.last_entry_ms[0]);
  INT(o, "last_shadow_entry_ms", e->policy.last_entry_ms[1]);
  json_object *budgets=json_object_new_array();
  double period_losses=0; unsigned available=0;
  for (int m=0;m<MARKETS;m++) {
    json_object *budget=json_object_new_object();
    double remaining=budget_remaining(e,m);
    STR(budget,"symbol",symbols[m]);
    NUM(budget,"limit",budget_limit(e));
    NUM(budget,"losses",e->budget.losses[m]);
    NUM(budget,"remaining",remaining);
    INT(budget,"renew_ms",e->budget.renew_ms[m]);
    INT(budget,"entries",e->budget.entries[m]);
    BOOL(budget,"available",remaining>0);
    available+=remaining>0;
    period_losses+=e->budget.losses[m];
    json_object_array_add(budgets,budget);
  }
  json_object_object_add(o,"exploration_budgets",budgets);
  INT(o,"exploration_available_assets",available);
  INT(o,"exploration_period_ms",EXPLORATION_PERIOD_MS);
  INT(o,"exploration_started_ms",e->budget.started_ms);
  NUM(o,"exploration_period_losses",period_losses);
  BOOL(o,"exploration_exhausted",available==0);
  STR(o, "calibration_source",
      "Actual closed shadow fills and policy exits; no horizon-return sizing");
  STR(o, "asset_isolation",
      "Independent market signals, calibration, trials and AI context; shared portfolio risk");
  INT(o, "research_started_ms", e->research.started_ms);
  NUM(o, "exploration_losses", e->research.exploration_losses);
  NUM(o, "exploration_loss_budget", budget_limit(e)*MARKETS);
  STR(o, "allocation",
      "One champion owner per asset; legacy positions settle before new allocation");
  INT(o, "ai_staged", e->research.staged_ai);
  INT(o, "ai_rejected", e->research.rejected_ai);
  const Histogram *fill = &e->research.fill_delay_ms, *ingest = &e->research.ingest_ns;
  NUM(o, "fill_delay_mean_ms", fill->n ? (double)fill->total / fill->n : 0);
  INT(o, "fill_delay_p50_upper_ms", histogram_percentile(fill, 50));
  INT(o, "fill_delay_p99_upper_ms", histogram_percentile(fill, 99));
  NUM(o, "ingest_mean_ns", ingest->n ? (double)ingest->total / ingest->n : 0);
  STR(o, "name", "FLUX / Perpetual Intelligence");
  STR(o, "mode", "PAPER — live market data, simulated execution");
  STR(o, "status", e->status);
  STR(o, "learning", e->learning);
  NUM(o, "now_ms", e->now_ms);
  NUM(o, "started_ms", e->started_ms);
  NUM(o, "capital", e->cfg.capital);
  NUM(o, "equity", e->equity);
  NUM(o, "net", e->equity - e->cfg.capital);
  NUM(o, "max_drawdown", e->max_dd);
  NUM(o, "ticks", e->ticks);
  NUM(o, "invalid", e->invalid);
  NUM(o, "duplicates", e->duplicates);
  NUM(o, "reconnects", e->reconnects);
  NUM(o, "promotions", e->promotions);
  NUM(o, "rollbacks", e->rollbacks);
  NUM(o, "audit_dropped", atomic_load(&runtime.events.dropped));
  NUM(o, "capture_dropped", record_dropped());
  BOOL(o, "halted", e->halted);
  BOOL(o, "connected", e->connected);
  NUM(o, "latency_mean_ns", e->ticks ? (double)e->latency_total_ns / e->ticks : 0);
  NUM(o, "latency_max_ns", e->latency_max_ns);
  uint64_t acc = 0, p99 = 0;
  for (int i = 0; i < LAT_BUCKETS; i++) {
    acc += e->latency[i];
    if (!p99 && acc >= (e->ticks * 99 + 99) / 100)
      p99 = 1ULL << (i + 1);
  }
  NUM(o, "latency_p99_upper_ns", p99);
  NUM(o, "ai_revision", e->ai_revision);
  NUM(o, "ai_expires_ms", e->ai_expires_ms);
  const char *indicators[] = {"Liquidity-weighted impulse / absorption",
                              "ETH-only impulse / local elasticity",
                              "Flow exhaustion / volatility-normalized reversal"};
  for (int m = 0; m < MARKETS; m++) {
    const Market *k = &e->market[m];
    json_object *v = json_object_new_object();
    STR(v, "symbol", symbols[m]);
    STR(v, "indicator", indicators[m]);
    NUM(v, "mid", k->mid);
    NUM(v, "spread_bps", k->mid ? (k->ask - k->bid) / k->mid * 10000 : 0);
    NUM(v, "flow", k->flow);
    NUM(v,"exploration_remaining",budget_remaining(e,m));
    NUM(v,"exploration_limit",budget_limit(e));
    INT(v,"exploration_renew_ms",e->budget.renew_ms[m]);
    NUM(v, "volume_flow", e->policy.feature[m].volume_flow);
    NUM(v, "slow_volume_flow", e->policy.feature[m].slow_flow);
    NUM(v, "persistent_pressure", e->policy.feature[m].pressure);
    NUM(v, "pressure", k->pressure);
    NUM(v, "stretch_bps", k->stretch);
    NUM(v, "volatility_bps", sqrt(k->variance));
    NUM(v, "quote_age_ms", k->recv_ms ? e->now_ms - k->recv_ms : 0);
    NUM(v, "samples", k->samples);
    BOOL(v, "valid", k->valid);
    json_object *weights = json_object_new_array();
    for (int i = 0; i < 3; i++)
      json_object_array_add(weights, json_object_new_double(e->ai_weights[m][i]));
    json_object_object_add(v, "ai_weights", weights);
    const Histogram *interval = &e->research.quote_interval_ms[m],
                    *age = &e->research.source_age_ms[m];
    NUM(v, "quote_interval_mean_ms", interval->n ? (double)interval->total / interval->n : 0);
    INT(v, "quote_interval_p50_upper_ms", histogram_percentile(interval, 50));
    NUM(v, "source_age_mean_ms", age->n ? (double)age->total / age->n : 0);
    BOOL(v, "ai_trial_active", e->research.ai[m].active);
    INT(v, "ai_valid_until_ms", e->research.ai[m].valid_until_ms);
    json_object *edges = json_object_new_array();
    for (int a = 0; a < AGENTS; a++) {
      double mean, lower;
      unsigned n;
      bool calibrated = research_edge(e, a, m, e->agent[a].last_signal[m], &mean, &lower, &n);
      json_object *edge = json_object_new_object();
      STR(edge, "agent", agent_names[a]);
      INT(edge, "samples", n);
      NUM(edge, "mean_net_bps", mean);
      NUM(edge, "lower_net_bps", lower);
      BOOL(edge, "calibrated", calibrated);
      json_object_array_add(edges, edge);
    }
    json_object_object_add(v, "edge_estimates", edges);
    json_object_array_add(markets, v);
  }
  for (int a = 0; a < AGENTS; a++) {
    const Agent *ag = &e->agent[a];
    json_object *v = json_object_new_object(), *lanes = json_object_new_array(),
                *blocked = json_object_new_object(), *sig = json_object_new_array();
    STR(v, "name", agent_names[a]);
    STR(v, "type", a == 3 ? "AI policy + deterministic executor" : "Deterministic");
    STR(v, "reason", ag->reason);
    for (int m = 0; m < MARKETS; m++)
      json_object_array_add(sig, json_object_new_double(ag->last_signal[m]));
    json_object_object_add(v, "signals", sig);
    for (int l = 0; l < LANES; l++) {
      json_object *s = stats_json(&ag->lane[l].stats);
      NUM(s, "threshold", ag->lane[l].threshold);
      NUM(s, "unrealized", engine_unrealized(e, a, l));
      json_object_array_add(lanes, s);
      for (int m = 0; m < MARKETS; m++) {
        const Position *p = &ag->lane[l].pos[m];
        if (!p->side && !p->pending)
          continue;
        json_object *x = json_object_new_object();
        STR(x, "agent", agent_names[a]);
        STR(x, "symbol", symbols[m]);
        NUM(x, "lane", l);
        NUM(x, "side", p->side ? p->side : p->pending);
        BOOL(x, "pending", p->pending != 0);
        NUM(x, "entry", p->entry);
        NUM(x, "qty", p->qty);
        NUM(x, "opened_ms", p->opened_ms);
        NUM(x, "stop_bps", p->stop_bps);
        NUM(x, "target_bps", p->target_bps);
        const PositionInfo *info = &e->research.position[a][l][m];
        INT(x, "policy_version", info->policy_version);
        INT(x, "policy_id", policy_lane(e, a, l, m));
        STR(x, "policy_name", a == 3 ? "Asset AI mixture" : policy_name(policy_lane(e, a, l, m)));
        INT(x, "trial_id", info->trial_id);
        BOOL(x, "exploration", info->exploration);
        BOOL(x, "legacy", info->policy_version == 0);
        json_object_array_add(positions, x);
      }
    }
    NUM(blocked, "warmup", ag->blocked_warmup);
    NUM(blocked, "signal", ag->blocked_signal);
    NUM(blocked, "spread", ag->blocked_spread);
    NUM(blocked, "risk", ag->blocked_risk);
    NUM(blocked, "stale", ag->blocked_stale);
    NUM(blocked, "cooldown", ag->blocked_cooldown);
    NUM(blocked, "liquidity", ag->blocked_liquidity);
    INT(blocked, "allocation", e->research.blocked_allocation[a]);
    INT(blocked, "edge_budget", e->research.blocked_edge[a]);
    json_object *trials = json_object_new_array();
    for (int m = 0; m < MARKETS; m++) {
      const AssetTrial *t = &e->research.trial[a][m];
      json_object *trial = json_object_new_object(), *variants = json_object_new_array();
      STR(trial, "symbol", symbols[m]);
      INT(trial, "trial_id", t->id);
      INT(trial, "started_ms", t->started_ms);
      BOOL(trial, "settling", t->settling);
      const PolicyTrial *pt = &e->policy.trial[a][m];
      INT(trial, "incumbent_policy", pt->incumbent);
      INT(trial, "candidate_policy", pt->candidate);
      STR(trial, "incumbent_name", a == 3 ? "Approved asset weights" : policy_name(pt->incumbent));
      STR(trial, "candidate_name", a == 3 ? "Proposed asset weights" : policy_name(pt->candidate));
      STR(trial, "phase",
          !pt->initialized ? "settling legacy positions"
          : pt->phase      ? "validation"
                           : "discovery");
      INT(trial, "discovery_closed", pt->discovery_candidate.n);
      NUM(trial, "discovery_net", pt->discovery_candidate.net);
      for (int l = 0; l < LANES; l++) {
        const Evaluation *ev = &t->eval[l];
        json_object *variant = stats_json(&t->stats[l]);
        INT(variant, "policy_version", t->version[l]);
        NUM(variant, "threshold", t->threshold[l]);
        unsigned policy = a==3 ? (l==1?1:0) : l==1 ? pt->candidate : pt->incumbent;
        double mean,lower;unsigned samples;
        bool calibrated=research_policy_edge(e,a,m,policy,e->agent[a].last_signal[m],&mean,&lower,&samples);
        INT(variant,"execution_samples",samples);
        NUM(variant,"execution_mean_bps",mean);
        NUM(variant,"execution_lower_bps",lower);
        BOOL(variant,"execution_calibrated",calibrated);
        INT(variant, "trial_closed", ev->n);
        NUM(variant, "trial_net", ev->net);
        NUM(variant, "trial_mean_bps", ev->n ? ev->bps / ev->n : 0);
        NUM(variant, "trial_max_drawdown", ev->max_dd);
        json_object_array_add(variants, variant);
      }
      json_object_object_add(trial, "variants", variants);
      json_object_array_add(trials, trial);
    }
    json_object_object_add(v, "asset_trials", trials);
    json_object_object_add(v, "blocked", blocked);
    json_object_object_add(v, "lanes", lanes);
    json_object_array_add(agents, v);
  }
  json_object_object_add(o, "markets", markets);
  json_object_object_add(o, "agents", agents);
  json_object_object_add(o, "positions", positions);
  return o;
}
void runtime_publish(Engine *e) {
  pthread_mutex_lock(&runtime.mu);
  if (runtime.proposal_ready && !runtime.proposal_mask) {
    runtime.proposal_mask = (1u << MARKETS) - 1;
    for (int m = 0; m < MARKETS; m++)
      runtime.asset_proposal_ms[m] = runtime.proposal_ms;
  }
  for (int m = 0; m < MARKETS; m++) {
    unsigned bit = 1u << m;
    if (runtime.proposal_mask & bit) {
      uint64_t at = runtime.asset_proposal_ms[m];
      if (research_stage_ai_asset(e, runtime.proposed_weights[m], m, at)) {
        runtime.proposal_mask &= ~bit;
        snprintf(runtime.ai_status, sizeof(runtime.ai_status),
                 "%s proposal in independent shadow evaluation", symbols[m]);
      } else if (e->now_ms >= at && e->now_ms - at > 1200000) {
        runtime.proposal_mask &= ~bit;
        snprintf(runtime.ai_status, sizeof(runtime.ai_status), "%s unstaged proposal expired",
                 symbols[m]);
      } else if (!e->research.ai[m].active)
        e->research.trial[3][m].settling = true;
    }
    if (!(runtime.proposal_mask & bit) && !e->research.ai[m].active)
      e->research.trial[3][m].settling = false;
  }
  runtime.proposal_ready = runtime.proposal_mask != 0;
  runtime.snapshot = *e;
  runtime.snapshot_event_head = atomic_load_explicit(&runtime.events.head, memory_order_acquire);
  runtime.ready = true;
  pthread_mutex_unlock(&runtime.mu);
}

json_object *runtime_json(bool *healthy) {
  Engine e;
  char model[80], status[160];
  uint64_t calls, errors, tokens, memory_errors, checked, trades, assets;
  int memory;
  bool enabled, ready;
  pthread_mutex_lock(&runtime.mu);
  e = runtime.snapshot;
  ready = runtime.ready;
  enabled = runtime.ai_enabled;
  snprintf(model, sizeof(model), "%s", runtime.model);
  snprintf(status, sizeof(status), "%s", runtime.ai_status);
  calls = runtime.ai_calls;
  errors = runtime.ai_errors;
  tokens = runtime.ai_tokens;
  memory = runtime.memory_status;
  memory_errors = runtime.memory_errors;
  checked = runtime.memory_checked_ms;
  trades = runtime.memory_trades;
  assets = runtime.memory_assets;
  pthread_mutex_unlock(&runtime.mu);
  json_object *o = engine_json(&e);
  STR(o, "ai_model", model);
  STR(o, "ai_status", status);
  INT(o, "ai_calls", calls);
  INT(o, "ai_errors", errors);
  INT(o, "ai_tokens", tokens);
  json_object *mem = json_object_new_object();
  STR(mem, "status",
      !enabled      ? "disabled"
      : memory == 1 ? "complete"
      : memory < 0  ? "failed"
                    : "pending");
  INT(mem, "errors", memory_errors);
  INT(mem, "checked_ms", checked);
  INT(mem, "completed_trade_rows", trades);
  INT(mem, "asset_rows", assets);
  json_object_object_add(o, "ai_memory", mem);
  uint64_t now = wall_ms();
  bool fresh = true;
  for (int m = 0; m < MARKETS; m++)
    fresh = fresh && e.market[m].valid && now >= e.market[m].recv_ms &&
            now - e.market[m].recv_ms <= 5000;
  bool mem_ok = !enabled || (memory == 1 && checked <= now && now - checked <= 1200000);
  *healthy = ready && fresh && mem_ok && !atomic_load(&runtime.storage_failed);
  BOOL(o, "ready", *healthy);
  BOOL(o, "all_markets_fresh", fresh);
  BOOL(o, "storage_ok", !atomic_load(&runtime.storage_failed));
  return o;
}
