#ifndef FLUX_H
#define FLUX_H
#include <json-c/json.h>
#include <libpq-fe.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#define MARKETS 3
#define AGENTS 4
#define LANES 3
#define EVENTS 4096
#define LAT_BUCKETS 32
#define STATE_VERSION 10
#define EXPLORATION_PERIOD_MS 86400000ULL
#define POLICIES 3
#define EDGE_WINDOW 64
#define OBSERVATIONS 64
#define AI_TRIAL_TTL_MS 86400000ULL
extern const char *symbols[MARKETS];
extern const char *agent_names[AGENTS];
typedef struct {
  double capital, notional, fee_bps, slip_bps, max_spread_bps, drawdown_pct;
  uint64_t warmup_ms, cooldown_ms, max_hold_ms, fill_delay_ms;
} Config;
typedef struct {
  double bid, ask, bid_qty, ask_qty, mid, fast, slow, variance, flow, pressure, impulse, stretch,
      funding;
  uint64_t quote_ms, recv_ms, start_ms, samples, trade_id, funding_ms;
  bool valid;
} Market;
typedef struct {
  int side, pending;
  double qty, entry, fee, stop_bps, target_bps, funding, signal;
  uint64_t opened_ms, due_ms, last_close_ms, accrued_ms;
} Position;
typedef struct {
  uint64_t entries, closed, wins, rejected;
  double net, gross, fees, funding, win_sum, loss_sum, sum_sq, max_dd, peak;
  uint64_t eval_n;
  double eval_sum, eval_sq;
} Stats;
typedef struct {
  Position pos[MARKETS];
  Stats stats;
  double threshold;
} Lane;
typedef struct {
  Lane lane[LANES];
  double last_signal[MARKETS];
  uint64_t blocked_warmup, blocked_signal, blocked_spread, blocked_risk, blocked_stale,
      blocked_cooldown, blocked_liquidity;
  char reason[80];
} Agent;
typedef struct {
  uint64_t at_ms;
  int market, agent, lane, side;
  char kind[24], reason[96];
  double price, qty, net, fee;
  uint64_t policy_version, trial_id;
  double expected_net_bps, cost_bps;
  bool exploration;
  unsigned policy_id;
  double entry_signal, volume_flow, persistent_pressure;
} Event;
typedef struct {
  Config cfg;
  Market market[MARKETS];
  Agent agent[AGENTS];
  uint64_t now_ms, started_ms, ticks, invalid, duplicates, reconnects, promotions, rollbacks,
      epoch_ms, latency[LAT_BUCKETS], latency_max_ns, latency_total_ns;
  double equity, peak, max_dd, ai_weights[MARKETS][3];
  uint64_t ai_expires_ms, ai_revision;
  bool halted, connected;
  char status[128], learning[160];
} EngineV7;
typedef struct {
  uint64_t n, total, max, buckets[LAT_BUCKETS];
} Histogram;
typedef struct {
  uint64_t n;
  double net, bps, bps_sq, peak, max_dd;
} Evaluation;
typedef struct {
  double threshold[LANES];
  uint64_t version[LANES], id, started_ms;
  Evaluation eval[LANES];
  Stats stats[LANES]; /* Asset-level results since this schema migration. */
  bool settling;
} AssetTrial;
typedef struct {
  uint64_t policy_version, trial_id, intent_ms;
  double expected_net_bps, cost_bps, notional;
  bool exploration;
} PositionInfo;
typedef struct {
  double values[EDGE_WINDOW], sum, sum_sq;
  unsigned count, next;
  uint64_t last_observation_ms;
} EdgeBucket;
typedef struct {
  uint64_t start_ms, due_ms, version[AGENTS];
  double bid, ask, signal[AGENTS];
} Observation;
typedef struct {
  bool active;
  double candidate[3], control[3];
  uint64_t expires_ms, valid_until_ms;
} AiTrial;
typedef struct {
  uint64_t started_ms, next_version, staged_ai, rejected_ai;
  AssetTrial trial[AGENTS][MARKETS];
  PositionInfo position[AGENTS][LANES][MARKETS];
  EdgeBucket edge[MARKETS][AGENTS][2][3];
  Observation observations[MARKETS][OBSERVATIONS];
  uint64_t last_observation_ms[MARKETS];
  AiTrial ai[MARKETS];
  int selected_agent[MARKETS], next_explorer[MARKETS];
  double exploration_losses;
  uint64_t blocked_allocation[AGENTS], blocked_edge[AGENTS];
  Histogram quote_interval_ms[MARKETS], source_age_ms[MARKETS], fill_delay_ms, ingest_ns;
} Research;
typedef struct {
  Config cfg;
  Market market[MARKETS];
  Agent agent[AGENTS];
  uint64_t now_ms, started_ms, ticks, invalid, duplicates, reconnects, promotions, rollbacks,
      epoch_ms, latency[LAT_BUCKETS], latency_max_ns, latency_total_ns;
  double equity, peak, max_dd, ai_weights[MARKETS][3];
  uint64_t ai_expires_ms, ai_revision;
  bool halted, connected;
  char status[128], learning[160];

  Research research;
} EngineV8;
typedef struct {
  double signed_fast, total_fast, signed_slow, total_slow;
  double volume_flow, slow_flow, pressure;
  uint64_t trade_ms, quote_ms, quotes;
} AssetFeatures;
typedef struct {
  unsigned incumbent, candidate, phase, previous_incumbent;
  bool initialized;
  Evaluation discovery_candidate, discovery_control, incumbent_outcomes;
  uint64_t rejected[POLICIES], promoted[POLICIES];
} PolicyTrial;
typedef struct {
  unsigned policy;
  bool tracked;
  double signal, flow, pressure;
} ExecutionMeta;
typedef struct {
  EdgeBucket all, bucket[2][3];
  uint64_t last_entry_ms, last_exit_ms;
} ExecutionCalibration;
typedef struct {
  uint64_t started_ms, last_entry_ms[2];
  AssetFeatures feature[MARKETS];
  PolicyTrial trial[AGENTS][MARKETS];
  ExecutionMeta meta[AGENTS][LANES][MARKETS];
  ExecutionCalibration calibration[MARKETS][AGENTS][POLICIES];
  unsigned ai_basis[MARKETS][LANES][3];
} PolicyResearch;
typedef struct {
  Config cfg;
  Market market[MARKETS];
  Agent agent[AGENTS];
  uint64_t now_ms, started_ms, ticks, invalid, duplicates, reconnects, promotions, rollbacks,
      epoch_ms, latency[LAT_BUCKETS], latency_max_ns, latency_total_ns;
  double equity, peak, max_dd, ai_weights[MARKETS][3];
  uint64_t ai_expires_ms, ai_revision;
  bool halted, connected;
  char status[128], learning[160];

  Research research;
  PolicyResearch policy;
} EngineV9;
typedef struct {
  uint64_t started_ms, renew_ms[MARKETS], entries[MARKETS];
  double losses[MARKETS];
} ExplorationBudget;
typedef struct {
  Config cfg;
  Market market[MARKETS];
  Agent agent[AGENTS];
  uint64_t now_ms, started_ms, ticks, invalid, duplicates, reconnects, promotions, rollbacks,
      epoch_ms, latency[LAT_BUCKETS], latency_max_ns, latency_total_ns;
  double equity, peak, max_dd, ai_weights[MARKETS][3];
  uint64_t ai_expires_ms, ai_revision;
  bool halted, connected;
  char status[128], learning[160];

  Research research;
  PolicyResearch policy;
  ExplorationBudget budget;
} Engine;
typedef struct {
  Event items[EVENTS];
  atomic_uint head, tail;
  atomic_ulong dropped;
} EventQueue;
typedef struct {
  pthread_mutex_t mu;
  Engine snapshot;
  bool ready;
  atomic_bool stop, workers_stop;
  unsigned snapshot_event_head;
  atomic_int storage_failed;
  EventQueue events;
  char database_url[1024], model[80], ai_status[160];
  double proposed_weights[MARKETS][3];
  uint64_t proposal_ms, ai_calls, ai_errors, ai_tokens;
  bool proposal_ready, recording;
  unsigned proposal_mask;
  uint64_t asset_proposal_ms[MARKETS];
  bool ai_enabled;
  int memory_status; /* 0 pending, 1 complete, -1 failed */
  uint64_t memory_errors, memory_checked_ms, memory_trades, memory_assets;
} Runtime;
extern Runtime runtime;
uint64_t wall_ms(void);
uint64_t mono_ns(void);
void config_default(Config *c);
void histogram_add(Histogram *h, uint64_t value);
uint64_t histogram_percentile(const Histogram *h, unsigned percent);
void research_init(Engine *e);
void budget_init(Engine *e);
void budget_advance(Engine *e);
double budget_limit(const Engine *e);
double budget_remaining(const Engine *e, int m);
void budget_close(Engine *e, int m, double net);
void budget_entry(Engine *e, int m);
void research_mark(Engine *e);
void research_tick(Engine *e, int market);
void research_close(Engine *e, int a, int l, int m, double net, double notional);
void research_maintenance(Engine *e);
bool research_stage_ai(Engine *e, double weights[MARKETS][3], uint64_t at);
bool research_ai_busy(const Engine *e);
bool research_stage_ai_asset(Engine *e, const double weights[3], int m, uint64_t at);
json_object *ai_asset_input(const Engine *e, const json_object *memory, int m);
bool ai_validate_asset(json_object *o, double weights[3]);
bool research_can_enter(const Engine *e, int a, int l, int m);
bool research_edge(const Engine *e, int a, int m, double signal, double *mean, double *lower,
                   unsigned *samples);
bool research_policy_edge(const Engine *e, int a, int m, unsigned policy, double signal, double *mean, double *lower, unsigned *samples);
double research_notional(const Engine *e, int a, int m, double signal, bool *exploration);
bool engine_restore_blob(Engine *e, int version, const void *data, size_t size, const Config *cfg);
uint64_t engine_horizon(const Engine *e, int m);
void policy_init(Engine *e);
void policy_trade(Engine *e, int m, double qty, int side, uint64_t at);
void policy_quote(Engine *e, int m);
const char *policy_name(unsigned policy);
unsigned policy_lane(const Engine *e, int a, int l, int m);
double policy_signal(const Engine *e, int a, int m, unsigned policy);
double engine_signal(const Engine *e, int a, int l, int m);
uint64_t policy_horizon(const Engine *e, int a, int l, int m);
void policy_record_close(Engine *e, int a, int l, int m, double net, double notional,
                         const char *reason);
bool config_load(Config *c, const char *path);
void engine_init(Engine *e, const Config *c, uint64_t now);
void engine_quote(Engine *e, int m, double bid, double ask, double bq, double aq,
                  uint64_t source_ms, uint64_t recv_ms);
void engine_trade(Engine *e, int m, double qty, int side, uint64_t id, uint64_t at);
void engine_disconnect(Engine *e);
void engine_maintenance(Engine *e, uint64_t now);
void engine_close_all(Engine *e, const char *reason);
double engine_unrealized(const Engine *e, int a, int l);
void engine_event(Engine *e, int a, int l, int m, const char *kind, const char *why, int side,
                  double price, double qty, double net, double fee);
bool event_pop(Event *v);
void runtime_publish(Engine *e);
json_object *engine_json(const Engine *e);
json_object *event_json(const Event *v);
void *storage_worker(void *arg);
bool storage_restore(Engine *e);
void record_enqueue(const char *data, size_t len, uint64_t recv);
bool record_pop(char *data, size_t cap, uint64_t *recv);
uint64_t record_dropped(void);
int record_export(const char *path);
void *http_worker(void *arg);
void *ai_worker(void *arg);
bool ai_read_memory(PGconn *db, json_object **out);
json_object *runtime_json(bool *healthy);
bool ai_validate(json_object *o, double weights[MARKETS][3]);
int stream_run(Engine *e, unsigned seconds);
int feed_parse(Engine *e, const char *data, size_t len, uint64_t recv);
int replay_run(Engine *e, const char *path);
#endif
