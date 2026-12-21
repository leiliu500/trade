#ifndef PERP_H
#define PERP_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <pthread.h>
#include <sqlite3.h>
#include <curl/curl.h>
#include <json-c/json.h>
#include <libpq-fe.h>

#define NS_MS UINT64_C(1000000)
#define SKILLS 4
#define STATE_VERSION 1
#define MAX_BODY (1024 * 1024)
typedef enum { PULSE, RECOIL, EXPLORE, AI_SKILL } Skill;
typedef enum { AGENT_UNKNOWN, AGENT_DETERMINISTIC, AGENT_AI } Agent;
typedef enum { AI_NOT_RECORDED, AI_NONE, AI_ALIGNED, AI_REDUCED_SIZE, AI_ENTRY_SIGNAL } AIInfluence;
typedef struct {
    char symbol[32], db[512], knowledge[256], ai_skill[256];
    char ai_url[512], ai_model[128], ai_key_env[64];
    bool deterministic, ai, pulse, recoil, explore;
    int poll_ms, stale_ms, warmup, explore_ms, cooldown_ms, max_hold_ms;
    int ai_interval_ms, ai_ttl_ms, ai_timeout_ms;
    double initial_balance, order_usd, leverage, risk_fraction;
    double max_spread_bps, stop_bps, take_bps, fee_bps, slippage_bps;
    double max_drawdown, daily_loss, max_depth_fraction;
    double min_move_bps, ai_confidence_min, memory_weight;
    bool ai_priority, tool_market_features, tool_skill_memory, tool_costs;
    bool ai_event_driven, deterministic_cost_gate;
    char ai_profile[32], supervisor_lesson[1024], policy_knowledge[2048];
} Config;
typedef struct {
    double pulse_threshold, recoil_threshold, fast_ms, slow_ms, vol_ms;
    double pulse_momentum_weight, pulse_pressure_weight, explore_size;
} Knowledge;
typedef struct { double qty_step, tick_size, contract_size; } Instrument;
typedef struct {
    double movement_bps, roundtrip_bps, required_bps, cost_coverage, price_confirmation_bps, book_support;
    bool passes;
    const char *reason;
} EntryQuality;
typedef struct {
    uint64_t time_ms, received_ms;
    uint64_t received_ns; /* Local monotonic receipt; never an exchange clock. */
    double bid, ask, bid_size, ask_size, mark, funding_hourly;
    bool suspended, post_only;
} Tick;
typedef struct {
    double mid, fast, slow, vol, pressure, pulse, recoil, spread_bps;
} Features;
typedef struct {
    int side;
    double confidence;
    uint64_t observed_ms, expires_ms;
    uint64_t input_ns;
    uint64_t request_id, request_started_ms, completed_ms;
    bool lookup_busy, request_pending;
    bool valid;
} Advice;
typedef struct { uint64_t trades, wins; double net; } SkillMemory;
typedef struct {
    int version;
    double balance, peak, day_start_equity, entry_price, qty, entry_fee, trade_funding;
    double fees, funding, realized, last_mark, last_funding;
    uint64_t ticks, entries, exits, blocked, started_ms, last_ms, opened_ms, closed_ms, day;
    int side, entry_skill;
    bool halted;
    Features features;
    SkillMemory skills[SKILLS];
} Engine;
typedef struct {
    int kind, side, skill; /* kind: 0 none, 1 open, 2 close */
    Agent entry_agent, decision_agent;
    AIInfluence ai_influence;
    uint64_t time_ms, decision_ns;
    uint64_t execution_ns, ai_input_ns;
    int64_t policy_version;
    double price, qty, fee, net, equity, score;
    char reason[64];
    json_object *audit;
    const char *audit_run;
} Event;
typedef struct { char *data; size_t used, cap; } Buffer;
typedef struct { CURL *curl; Buffer body; uint64_t request_ns; } Market;
typedef struct { sqlite3 *db; PGconn *pg; int lock_fd; } Memory;
typedef struct Stream Stream;
#define LATENCY_WINDOW 128
typedef struct {
    uint64_t samples[LATENCY_WINDOW], count, last_ns, observed_ms;
    unsigned used, next;
} LatencyStats;
typedef struct {
    uint64_t started_ms;
    LatencyStats decision, execution[3], persistence[3], trading[3], ai_signal_trading;
} EngineLatency;
#define AI_AUDIT_QUEUE 32
typedef struct {
    uint64_t request_id, input_ms, started_ms, completed_ms;
    double duration_ms, queue_ms, pulse, recoil, pressure;
    int side, trigger;
    double confidence;
    bool valid, usage_known;
    uint64_t input_tokens, cached_tokens, output_tokens;
} AIRequestAudit;
typedef struct {
    uint64_t starts[8], last_ns;
    unsigned used, next;
    Features features;
    int position;
} AISchedule;
typedef struct {
    pthread_t thread;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    Config config;
    bool stop, started, pending;
    Tick tick;
    Features features;
    double equity, realized;
    uint64_t entries, requests, failures;
    uint64_t started_ms;
    LatencyStats decision_latency;
    AISchedule schedule;
    int position;
    bool in_flight;
    AIRequestAudit audit_queue[AI_AUDIT_QUEUE];
    unsigned audit_head, audit_count;
    uint64_t audit_dropped;
    Advice advice;
    char context[16384];
    char skill_memory[2048];
} AIWorker;

uint64_t monotonic_ns(void);
uint64_t realtime_ms(void);
void sleep_ms(int ms);
void config_defaults(Config *c);
int config_load(Config *c, const char *path, char *error, size_t cap);
int config_validate(const Config *c, char *error, size_t cap);
int knowledge_load(Knowledge *k, const char *path, char *error, size_t cap);
void knowledge_defaults(Knowledge *k);
bool json_number(json_object *o, const char *key, double *out);
json_object *json_parse_strict(const char *body);
int read_text(const char *path, char *out, size_t cap);
void engine_init(Engine *e, const Config *c);
double engine_equity(const Engine *e, double mark);
bool tick_valid(const Tick *t, const Config *c, uint64_t last_ms);
Event engine_step(Engine *e, const Config *c, const Knowledge *k,
                  const Instrument *i, const Tick *t, const Advice *a);
const char *skill_name(int skill);
Agent agent_for_skill(int skill);
const char *agent_name(Agent agent);
const char *ai_influence_name(AIInfluence influence);
int market_init(Market *m);
void market_destroy(Market *m);
int http_json(CURL *curl, Buffer *b, const char *url, const char *post,
              struct curl_slist *headers, long timeout_ms, char *error, size_t cap);
int market_instrument(Market *m, const char *symbol, Instrument *i, char *err, size_t cap);
int instrument_parse(const char *body, const char *symbol, Instrument *i);
int ticker_parse(const char *body, const char *symbol, uint64_t received_ms, Tick *t);
int market_tick(Market *m, const char *symbol, Tick *t, char *err, size_t cap);
bool advice_parse(const char *body, uint64_t observed_ms, uint64_t ttl_ms, Advice *a);
int ai_start(AIWorker *w, const Config *c, char *error, size_t cap);
void ai_submit(AIWorker *w, const Engine *e, const Tick *t);
Advice ai_latest(AIWorker *w);
void ai_stop(AIWorker *w);
int ai_schedule_due(const Config *c,const AISchedule *s,const Features *f,int position,uint64_t now_ns);
void ai_schedule_started(AISchedule *s,const Features *f,int position,uint64_t now_ns);
unsigned ai_audit_drain(AIWorker *w,AIRequestAudit *out,unsigned cap);
int deterministic_signal(const Engine *e,const Config *c,const Knowledge *k,const Tick *t,int *skill,double *score,double *scale);
EntryQuality entry_quality(const Features *f,const Config *c,const Instrument *i,const Tick *t,int side,int skill);
int audit_schema(PGconn *pg);
json_object *opportunity_payload(const Engine *before,const Engine *after,const Config *c,const Knowledge *k,const Instrument *i,const Tick *t,const Advice *a,const Event *v);
int audit_observation(PGconn *pg,const char *run,const char *lane,int64_t policy,const Engine *before,const Engine *after,const Config *c,const Knowledge *k,const Instrument *i,const Tick *t,const Advice *a,const Event *v);
int audit_requests(PGconn *pg,const char *run,const char *lane,int64_t policy,AIWorker *ai);
int audit_write_observation(PGconn *pg,const char *run,const char *lane,int64_t policy,uint64_t time_ms,json_object *payload);
int memory_open(Memory *m, const char *path, const char *source, const Config *c, Engine *e, char *err, size_t cap);
int memory_save(Memory *m, const Engine *e, const Tick *t, const Event *v);
void memory_close(Memory *m);
int memory_report(const char *path);
int pg_memory_open(Memory *m,const char *url,const char *source,const Config *c,Engine *e,char *err,size_t cap);
int pg_memory_save(Memory *m,const Engine *e,const Tick *t,const Event *v);
int pg_memory_report(const char *url);
int pg_telemetry_save(Memory *m,const Engine *e,const Config *c,const Knowledge *k,const Tick *t,const Event *v,AIWorker *ai,uint64_t durable_ns,const EngineLatency *latencies);
void latency_record(LatencyStats *stats,uint64_t duration_ns,uint64_t observed_ms);
json_object *latency_json(const LatencyStats *stats);
void latency_fill(EngineLatency *stats,const Event *v,const Tick *t,uint64_t committed_ns,uint64_t durable_ns,uint64_t observed_ms);
json_object *policy_payload(const Config *c,const Knowledge *k);
int policy_validate(const char *body,const Config *base,const Knowledge *base_k,Config *out,Knowledge *out_k,char *error,size_t cap);
int policy_schema(PGconn *pg);
int policy_read(Memory *m,bool restore,int64_t current,int64_t *version,char *body,size_t cap);
int policy_ack(Memory *m,int64_t version,const char *status,const char *message);
int policy_supervised_ready(Memory *m,int64_t version);
int policy_store_baseline(Memory *m,const Config *c,const Knowledge *k);
int stream_parse(const char *body,const char *symbol,const Tick *reference,Tick *tick);
Stream *stream_start(const char *symbol,const Tick *reference);
int stream_next(Stream *s,Tick *t);
void stream_stop(Stream *s);
#endif
