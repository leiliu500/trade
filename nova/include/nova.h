#ifndef NOVA_H
#define NOVA_H
#include <json-c/json.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define N_GROUPS 5
#define N_ASSETS 37
#define N_EVENTS 1024
#define N_VERSION 3
#define N_CHECKPOINT_VERSION 5
#define N_CAPTURE 2048
#define N_PATH 120
#define N_CRYPTO_TREND_RULE "Crypto 15-minute trend v3.1"
#define N_CRYPTO_RESUME_RULE "Crypto trend resumption v3.2"
#define N_CRYPTO_ENTRY_RULE "Crypto adaptive v3.3"
#define N_CRYPTO_TREND_MS 900000ULL
#define N_CRYPTO_COOLDOWN_MS 300000ULL
#define N_TREND_POINTS (N_CRYPTO_TREND_MS/1000+2)
#define N_SPY_RECHECK_RULE "SPY fill threshold recheck"
#define N_SPY_DIRECTIONAL_RULE "SPY directional anchor v3.1"
#define N_SPY_ENTRY_RULE "SPY trend and reclaim v3.2"
#define N_SPY_POLICY_REVISION 3
#define N_SPY_FOLLOW_MS 60000ULL
#define N_QQQ_TREND_RULE "QQQ trend and breakout v3.2"
#define N_QQQ_REVISION 2
#define N_QQQ_ENTRY_RULE "QQQ sustained entry v3.1"
#define N_EARLIER_ENTRY_RULE "Next-quote paper fill"
typedef enum { CRYPTO, UNDERLYING, OPTION } AssetClass;
typedef enum { WAIT_DATA, WARMUP, WEAK_SIGNAL, WIDE_SPREAD, NO_CONTRACT,
               COOLDOWN, RISK_LIMIT, SESSION_CLOSED, AI_EXPIRED, NO_LIQUIDITY,
               ALLOCATED, N_REASONS } Reason;
extern const char *n_groups[N_GROUPS], *n_reasons[N_REASONS];
typedef struct {
  double capital, crypto_size, option_size, crypto_fee_bps, option_fee,
         slippage_bps, drawdown_pct, funding_bps_hour;
  uint64_t warmup_ms, cooldown_ms, fill_delay_ms;
} NConfig;
typedef struct {
  char symbol[32];
  AssetClass kind;
  int group, direction;
  double strike;
  uint64_t expiry_ms;
  bool eligible, valid;
  double bid, ask, bq, aq, mid, fast, slow, variance, pressure, flow,
         impulse, stretch, last_trade;
  uint64_t source_ms, recv_ms, start_ms, samples, trade_ms, trade_id;
} NAsset;
typedef struct {
  int asset, owner, pending, side; /* pending: 1 entry, -1 exit; side: long +1 / short -1 */
  double qty, entry, entry_fee, signal, stop_bps, target_bps, funding;
  uint64_t opened_ms, due_ms, intent_ms, last_close_ms, accrued_ms;
  char exit_reason[32];
} NPosition;
typedef struct {
  uint64_t entries, closed, wins, skipped[N_REASONS];
  double net, gross, fees, win_sum, loss_sum, sum_sq, signal, funding;
  char reason[64];
} NStats;
typedef struct {
  double weights[3], threshold;
  uint64_t expires_ms, revision;
  char model[64], rationale[240];
} NPolicy;
typedef struct {
  uint64_t seq, at_ms, latency_ms;
  int group, agent, side;
  char symbol[32], kind[24], reason[64];
  double price, qty, net, fee, signal, funding;
} NEvent;
/* Append-only checkpoint extension: the version-2 prefix remains byte-compatible. */
typedef struct { double min_hold_s, reversal_s, target_cost_multiple; } NExitPolicy;
typedef struct {
  double prices[N_PATH], features[3], noise_bps, range_bps, efficiency;
  uint64_t times[N_PATH], count, sampled_ms, session_ms, observed_ms;
  double volume, turnover, quote_sum, quote_count, anchor, reclaim;
  double opening_high, opening_low;
  bool partial_session;
} NFeatures;
typedef struct {
  unsigned strategy_version;
  NPolicy policy;
  NExitPolicy exits;
  double entry_features[3], entry_underlying, entry_spread_bps, cost_bps, entry_price, entry_fee;
  double mfe_bps, mae_bps, exit_features[3];
  uint64_t entry_seq, reversal_since_ms, reversal_last_ms, opened_ms;
} NTradeMeta;
typedef struct {
  uint64_t seq, at_ms, source_ms;
  int asset;
  double bid, ask, bq, aq, flow, features[3];
  char symbol[32];
} NCapture;
typedef struct {
  uint64_t since_ms, since_seq, capture_seq, capture_at[N_ASSETS];
  NFeatures features[N_GROUPS];
  NTradeMeta trades[N_GROUPS], event_meta[N_EVENTS];
  NExitPolicy exits[N_GROUPS];
  NStats performance[N_GROUPS][2];
  NCapture captures[N_CAPTURE];
} NExtension;
typedef struct {
  uint64_t next_reset_ms;
  double drawdown_pct;
  bool enabled;
} NDailyRisk;
/* Per-underlying full-ledger totals for earlier, current and unknown rules. */
typedef struct {
  NStats stats[3][2];
  NEvent entry;
  uint64_t last_seq;
  bool open, ready;
} NRuleTotals;
typedef struct {
  uint64_t at[N_TREND_POINTS];
  double mid[N_TREND_POINTS];
  unsigned first, count;
} NCryptoTrend;
typedef enum { N_WAIT, N_PULLBACK, N_MOMENTUM, N_RANGE_REVERSAL, N_SETUPS } NCryptoSetup;
typedef struct { uint64_t at; double mid; } NPoint;
typedef struct {
  NPoint stock[182],premium[N_ASSETS-5][62];
  uint64_t count,quotes[N_ASSETS-5],session;
} NQQQHistory;
typedef struct {
  double move5,move20,move60,move180,acceleration,noise;
  bool short_ready,ready,failed_up,failed_down;
} NQQQPath;
typedef struct {
  unsigned version;
  NConfig cfg;
  NAsset assets[N_ASSETS];
  NPosition positions[N_GROUPS];
  NStats stats[N_GROUPS][2];
  NPolicy policies[N_GROUPS];
  int next_owner[N_GROUPS];
  NEvent events[N_EVENTS];
  uint64_t event_seq, now_ms, started_ms, ticks, invalid, decision_ns,
           decision_max_ns, latency_buckets[32], fill_ms, fills,
           market_open_ms, market_close_ms, calendar_checked_ms;
  double cash, equity, peak, max_dd;
  bool halted, storage_ok, stream_up[3];
  char stream_status[3][128];
  NExtension ext;
  NDailyRisk daily_risk; /* appended to the exact version-3 checkpoint prefix */
  NRuleTotals rule_totals; /* appended to the exact version-4 checkpoint prefix */
  /* Derived from the execution ledger on restore. Keep the v5 disk format. */
  NRuleTotals spy_rule_totals;
  NRuleTotals crypto_rule_totals[3];
  NQQQHistory qqq; /* Derived observations, outside the checkpoint prefix. */
  NCryptoSetup pending_setup[3]; /* Pending orders are cancelled on restore. */
  NCryptoTrend trend[3]; /* New observations required after reconnect or restart. */
#ifdef NOVA_CRYPTO_AUDIT
  bool legacy_crypto,trend_only,resume_only;
#endif
} NEngine;
static inline bool n_calendar_fresh(const NEngine *e,uint64_t now) {
  return e->calendar_checked_ms&&now>=e->calendar_checked_ms&&now-e->calendar_checked_ms<=120000;
}
static inline bool n_options_open(const NEngine *e,uint64_t now) {
  return n_calendar_fresh(e,now)&&e->market_open_ms&&now>=e->market_open_ms&&now<e->market_close_ms;
}
#define N_CHECKPOINT_BYTES offsetof(NEngine,spy_rule_totals)
/* QQQ lives in the checkpoint prefix. Other totals are derived on restore. */
#define N_TOTALS(e,g) ((g)==4?&(e)->rule_totals:(g)==3?&(e)->spy_rule_totals:&(e)->crypto_rule_totals[g])
static inline bool n_selective_crypto(const NEngine *e,int g) {
#ifdef NOVA_CRYPTO_AUDIT
  if(e->legacy_crypto)return false;
#else
  (void)e;
#endif
  return g<3;
}
typedef struct {
  NAsset near[2][4], target[2][4];
  double near_rank[2][4], target_rank[2][4];
} NContractSelection;
typedef struct {
  NAsset contracts[32];
  unsigned count;
  uint64_t revision, market_open_ms, market_close_ms, checked_ms;
  char status[128];
} NCatalog;
typedef struct {
  pthread_mutex_t mu;
  NEngine snapshot;
  NCatalog catalog;
  NPolicy proposals[N_GROUPS];
  NExitPolicy proposal_exits[N_GROUPS];
  bool proposal_ready[N_GROUPS];
  atomic_bool stop, workers_stop, storage_failed;
  char ai_status[128];
  uint64_t ai_calls, ai_errors, ai_tokens, ai_retry_ms;
  bool credentials, ai_enabled;
} NRuntime;
extern NRuntime nr;
const char *n_feature_name(int group, int index);
void n_features(NEngine *e, int group, bool reset);
double n_signal(const NEngine *e, int group, const NPolicy *policy);
typedef struct {
  bool ready;
  double move15,move60,prior4,prior14,location,prior_high,prior_low,range_start,mid15;
} NCryptoPath;
NCryptoPath n_crypto_path(const NEngine *e,int group);
const char *n_crypto_setup_name(NCryptoSetup setup);
const char *n_crypto_setup(const NEngine *e,int g,int side,const NFeatures *f,NPolicy *policy,NCryptoSetup *setup);
const char *n_crypto_gain_exit(const NEngine *e,int g,double net_bps);
const char *n_crypto_rule(const NEngine *e);
double n_crypto_cost(const NEngine *e,int group);
double n_crypto_trend(const NEngine *e,int group);
void n_fill_features(NEngine *e,int group,NFeatures *preview);
bool n_directional_spy(int group,int agent,const NPolicy *policy);
double n_decision_score(int group,int agent,const NPolicy *policy,const NFeatures *features,double values[3]);
typedef struct {
  double trend, momentum, location;
  bool ready;
} NSpyPath;
bool n_spy_invalidated(const NEngine *e,int direction);
NSpyPath n_spy_path(const NFeatures *f);
void n_spy_indicators(const NFeatures *f,double out[3]);
const char *n_spy_entry_block(const NEngine *e,int direction,const NFeatures *f,
                              const double values[3],NPolicy *policy);
double n_score_values(const double values[3],const NPolicy *policy);
double n_feature_score(const NFeatures *f,const NPolicy *policy);
void n_qqq_observe(NEngine *e,int asset,bool reset);
NQQQPath n_qqq_path(const NEngine *e);
const char *n_qqq_trend_block(const NEngine *e,int side,NPolicy *policy);
double n_option_cost(const NEngine *e,const NAsset *a);
double n_qqq_range(const NEngine *e,int asset);
const char *n_qqq_exit(const NEngine *e,int direction,double net_bps);
const char *n_qqq_entry_block(const NEngine *e, int direction);
NPolicy n_baseline(int group);
NExitPolicy n_exit_defaults(int group);
bool n_exit_validate(json_object *o, NExitPolicy *p);
bool n_upgrade(NEngine *e, const void *data, size_t len);
json_object *n_event_detail(const NEngine *e, const NEvent *v);
const char *n_entry_rule(const NEngine *e, const NEvent *event);
void n_entry_rule_stats(const NEngine *e, int group, int agent, const char *rule,
                       NStats *stats, uint64_t *unmatched_closes);
const char *n_current_rule(int group,int agent);
bool n_rule_record(NRuleTotals *totals, const NEvent *event, uint64_t entry_seq);
bool n_rule_totals_valid(const NEngine *e);
void n_rule_stats(const NEngine *e, int group, int agent, const char *rule, NStats *stats);
void n_selection_init(NContractSelection *selection);
void n_selection_add(NContractSelection *selection, const NAsset *asset, double underlying, uint64_t now);
unsigned n_selection_finish(const NContractSelection *selection, NAsset out[8]);
json_object *n_capture_json(const NCapture *v);
uint64_t n_wall(void);
uint64_t n_mono(void);
void n_defaults(NConfig *c);
bool n_config(NConfig *c);
void n_init(NEngine *e, const NConfig *c, uint64_t now);
int n_find(const NEngine *e, const char *symbol);
int n_contract(NEngine *e, const NAsset *contract);
void n_quote(NEngine *e, int i, double bid, double ask, double bq, double aq,
             uint64_t source, uint64_t recv);
void n_trade(NEngine *e, int i, double price, double qty, uint64_t at);
void n_tick(NEngine *e, uint64_t now);
bool n_resume_paper(NEngine *e);
double n_drawdown_limit(const NEngine *e);
bool n_daily_risk_pending(const NEngine *e);
bool n_configure_daily_risk(NEngine *e, double percent);
void n_disconnect(NEngine *e, int channel);
void n_revalidate(NEngine *e);
void n_publish(NEngine *e);
void n_event(NEngine *e, int group, int agent, int asset, const char *kind,
             const char *reason, double price, double qty, double net, double fee,
             double signal, uint64_t latency);
json_object *n_json(const NEngine *e);
json_object *n_event_json(const NEvent *v);
json_object *n_agent_context(const NEngine *e, int group);
bool n_policy_validate(json_object *o, NPolicy *p);
uint64_t n_timestamp(json_object *v);
int n_feed(NEngine *e, json_object *messages, uint64_t recv);
int n_kraken_feed(NEngine *e, json_object *message, uint64_t recv);
json_object *n_decode(const void *data, size_t len, bool packed);
int n_stream(NEngine *e, unsigned seconds);
json_object *n_get(const char *url, long *status);
json_object *n_response(json_object *body, long *status, uint64_t *retry_after_s);
void *n_catalog_worker(void *arg);
void *n_ai_worker(void *arg);
void *n_http_worker(void *arg);
void *n_storage_worker(void *arg);
bool n_restore(NEngine *e);
bool n_save(const NEngine *e);
void n_storage_finish(void);
json_object *n_member(json_object *o, const char *key);
const char *n_string(json_object *o, const char *key);
double n_number(json_object *o, const char *key);
#endif
