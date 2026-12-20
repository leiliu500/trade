#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <json-c/json.h>

#define NPAIR 2
#define DEPTH 10
#define BAND_MAX 20
#define WINDOW 901
#define FAST_SLOTS 64
#define AUDIT 128
#define HOUR 3600000LL
#define MAX_AGE 4000
#define SPEC_TTL (3*HOUR)
#define FACTORS 13
#define HORIZONS 5
#define TRAIN_ROWS 14400
#define TEST_ROWS 7200
#define BATCH_ROWS (TRAIN_ROWS+2*TEST_ROWS)
#define ENGINES 2
#define LEGACY_CANDIDATES (HORIZONS*(FACTORS+1)*6)
#define FAMILIES 4
#define CANDIDATES (LEGACY_CANDIDATES+3*2*6)
#define SEARCH_BUDGET 48
#define QUALIFICATION_VERSION 2
#define MODEL_TTL (3*HOUR)
typedef int64_t Time;
typedef json_object Json;
extern const char *const symbols[NPAIR];

typedef struct { double usd, initial, maintenance; } Band;
typedef struct {
    double tick, lot, max_units, multiplier;
    Band bands[BAND_MAX];
    int count;
    Time received;
    bool enabled;
} Instrument;
typedef struct { double px, units; } Level;
typedef struct {
    Level bid[DEPTH], ask[DEPTH];
    int nb,na;
    Time stamp;
    uint64_t updates;
    bool synced;
} Depth;
typedef struct {
    int anchor, hold_s, family;
    double weight[2*FACTORS], buffer, stop_scale;
} Model;
enum OpportunityBlock {
    OP_DISABLED,OP_NO_MODEL,OP_MARKET,OP_HISTORY,OP_FLOW,OP_FUNDING,
    OP_ABSORPTION,OP_HORIZON,OP_RANGE,OP_PREDICTION,OP_END_WINDOW,
    OP_POSITION,OP_PENDING,OP_COOLDOWN,OP_RISK,OP_COLLATERAL,OP_SETUP,OP_COUNT
};
enum OrderCause {
    OC_MARKET,OC_COLLATERAL,OC_RISK,OC_MODEL,OC_EXPIRED,OC_DISABLED,
    OC_RANGE,OC_PREDICTION,OC_FLOW,OC_ABSORPTION,OC_FUNDING,OC_HORIZON,
    OC_CONFIRMATION,OC_LOTS,OC_MARGIN,OC_OTHER,OC_SETUP,OC_COUNT
};
typedef struct {
    uint64_t queued,cancelled,rejected,entry_fills,exit_fills;
    uint64_t cancel_causes[OC_COUNT],reject_causes[OC_COUNT];
} Decisions;
typedef struct {
    uint64_t evaluated,usable,above_cost,signals,entry_ready,blocked[OP_COUNT];
    Time first,through;
} Funnel;
enum ReplayInvalid { REPLAY_OK,REPLAY_GAP,REPLAY_HALT,REPLAY_FUNDING,REPLAY_OPEN,REPLAY_NONFINITE };
typedef struct {
    int trades, wins;
    double net, drawdown;
    bool valid;
    int eligible, cost_blocked, queued, cancelled, active_blocks;
    Funnel funnel;
    Decisions execution;
    int invalid_reason;
} Score;
typedef struct {
    int requested,insufficient_labels,evaluated,invalid,with_signals,with_orders,with_fills,with_trades,profitable;
    int completed;
    Funnel funnel;
    Decisions execution;
} SearchDiagnostics;
typedef struct {int id,labels;bool evaluated;Score score;} CandidateAudit;
typedef struct {int count;CandidateAudit items[CANDIDATES];} ResearchAudit;
typedef struct {
    Time through, split, tested, updated, origin_tested;
    Time test_first[2],test_last[2];
    int renewals;
    int rows, fitted, candidates, labels;
    int candidate_id;
    double objective;
    Instrument contract;
    Model model;
    Score train, test[2], baseline[2];
    Score stress[2], stress_baseline[2], horizon[HORIZONS];
    int horizon_candidates[HORIZONS];
    int horizon_invalid[HORIZONS];
    SearchDiagnostics search,horizon_search[HORIZONS],family_search[FAMILIES];
    bool approved, validated;
    const char *reason;
} Study;
typedef struct {
    Time now, end;
    Depth book;
    double mark, funding, rate, size, cost, range, x[FACTORS];
    double slow_range[2], location[2], deviation[2], breakout[2];
    int baseline;
    bool eligible, market_eligible;
} Frame;
typedef struct {
    Time stamp,end;
    double mark, hourly_usd, hourly_rate, interest;
    bool suspended;
} Reference;
typedef struct {
    Time at;
    double mid, aggressive, volume;
} Bucket;
typedef struct {
    Time at;
    double mid, bids, asks;
} BookSample;
typedef struct {
    Time started, ended;
    double target, elapsed;
    bool active;
} Recovery;
typedef struct {
    BookSample frames[FAST_SLOTS];
    Recovery bid, ask;
    Time stamp;
    uint64_t updates;
    double prev_bids, prev_asks;
} BookWindow;
// A copy goes into the journal at decision time, before simulated latency.
typedef struct {
    Time at;
    int side;
    double depletion, impact, absorption, lag, recovery;
    double bid_ms, ask_ms, buy_bp, sell_bp, size;
    double gross, cost, net;
    Time model_id;
    double prediction, threshold;
    const char *gate;
    bool usable,above_cost;
    int blocker;
} Reading;
typedef struct {
    Reading pending;
    Time filled;
    double entry, funding;
    int completed, positive, missed;
    double mean_projection, mean_return;
} Forecast;
typedef struct {
    Bucket samples[WINDOW];
    BookWindow window;
    Reading current, probe;
    Forecast checks[2]; // nonpositive and positive net scenarios
    Time started, last_sample, last_trade;
    Time last_rejection;
    const char *rejection;
    double flow, depth, range, impulse, response, hurdle, intensity;
    double high, low, latest, oldest, path;
    double slow_high[2], slow_low[2], slow_oldest[2], slow_path[2], slow_sum[2];
    double slow_range[2], slow_impulse[2], slow_response[2];
    double location[2], deviation[2], breakout[2];
    int slow_count[2];
    int direction;
    int baseline;
    uint64_t setups;
    // Track the result of an independent, delayed 60-second quote observation.
    Time probe_at, probe_filled;
    int probe_side;
    double probe_entry, probe_funding, mean_net;
    int observed, positive;
} Signal;
typedef struct {
    double units, basis, entry_fee, peak_move, accrued, trade_net;
    double order_usd;
    char request_id[65];
    double stop_bp, target_bp;
    int hold_s;
    Time model_id;
    double net, paid, funding, liquidation_fee;
    Time opened, funded_to, cooldown, missing_ms;
    int order; // signed order direction
    bool reduce;
    char reason[40];
    Time sent;
    double initial, maintenance;
    int roundtrips, wins;
} Position;
typedef struct {
    Depth book;
    Instrument contract;
    Reference ref;
    Position pos;
    Signal s;
    Study study, progress;
    Decisions decisions;
    Funnel opportunities;
    int64_t trade_id;
    uint64_t trade_count;
    const char *gate;
} Pair;
typedef struct {
    double deposit, max_trade, leverage, fee_bp, slip_bp, risk_pct, halt_pct;
    int latency_ms;
} Limits;
typedef struct {
    Time at;
    uint64_t id;
    int pair;
    char kind[24], note[96];
    double units, price, fee, pnl;
    Reading signal;
    char request_id[65];
} Entry;
typedef struct {
    Pair pairs[NPAIR];
    Limits cfg;
    Time now, start;
    bool connected, online, halted, liquidating, incomplete, discretionary;
    double wallet, balance, equity, initial, maintenance, high, worst_dd, exposure;
    int liquidations, fills;
    uint64_t seq, steps, nanos, max_ns, latency[16];
    Entry events[AUDIT];
} Desk;

Limits defaults(void);
void reset(Desk *, Limits, Time);
void report(Desk *,int,const char *,const char *,double,double,double,double);
void disconnect_feed(Desk *);
void reference(Desk *,int,Reference);
void flow_tick(Pair *,Time,double);
void reset_signal(Signal *);
void measure(Desk *,int,double,double,double);
void evaluate(Desk *,Time);
void manage_pair(Desk *,int);
void value_account(Desk *);
bool capture_frame(const Desk *,int,Frame *);
Json *frame_json(const Frame *);
bool parse_frame(Json *,Frame *);
void restore_trailing_features(Frame *,int);
void research(const Frame *,int,const Instrument *,Limits,Study *);
void research_selected(const Frame *,int,const Instrument *,Limits,const bool *,Study *);
void research_diagnosed(const Frame *,int,const Instrument *,Limits,const bool *,Study *,ResearchAudit *);
Json *research_audit_json(const ResearchAudit *);
Json *search_diagnostics_json(const SearchDiagnostics *);
Json *funnel_json(const Funnel *,const Decisions *,int);
void observe_opportunity(Desk *,int,int,bool,bool,bool);
void search_observe(SearchDiagnostics *,const CandidateAudit *);
int order_cause(const char *);
void deterministic_plan(Time,int,Json *,bool *);
bool extend_plan(Json *,bool *,int *);
Json *training_brief(const Frame *,int);
void benchmark_step(Desk *,const Desk *,bool);
void sync_market(Desk *,const Desk *);
void manual_step(Desk *,const Desk *);
enum ManualAction { MANUAL_BUY,MANUAL_SELL,MANUAL_CLOSE,MANUAL_CANCEL };
typedef struct {double units,entry,exit,entry_fee,roundtrip_usd,cost_bp;} ManualQuote;
bool manual_quote(const Desk *,int,int,double,ManualQuote *);
const char *manual_order(Desk *,int,int,double,const char *);
typedef struct {int training_trades,test_trades,quarters;} ActivityPolicy;
ActivityPolicy activity_policy(int);
bool training_qualified(const Study *,const Limits *);
bool renew_model(const Frame *,int,Limits,Study *);
bool parse_study(Json *,const Instrument *,Study *);
void validate_model(const Frame *,const Instrument *,Limits,Study *);
Json *study_json(const Study *);
bool using_model(const Pair *,Time);
void apply_model(Desk *,int);
void exit_limits(const Pair *,Time,double *,double *,int *);
bool publish_study(Desk *,int,const Study *);
bool ready(const Desk *,int);
double exit_value(const Desk *,int);
double execution(const Pair *,int,double,double,double *);
bool parse_instruments(Json *,Time,Instrument *);
Json *summary(const Desk *,int64_t);
bool dispatch(Desk *,Time,const char *,size_t);
Time instant(const char *);
Time utc_ms(void);
uint64_t clock_ns(void);
int serve(Desk *);
void push_snapshot(const Desk *);
bool data_start(Desk *);
void data_pump(Desk *);
void data_benchmarks(const Desk *);
bool data_failed(void);
void data_stop(Desk *);
static inline Json *field(Json *o,const char *key) {return json_object_object_get(o,key);}
static inline const char *word(Json *o,const char *key) {
    Json *v=field(o,key); return json_object_is_type(v,json_type_string)?json_object_get_string(v):"";
}
double scalar(Json *,const char *);
void putn(Json *,const char *,double);
void putsj(Json *,const char *,const char *);
void puti(Json *,const char *,int64_t);
void putb(Json *,const char *,bool);
