#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <json-c/json.h>

#define NPAIR 2
#define DEPTH 10
#define BAND_MAX 20
#define WINDOW 181
#define FAST_SLOTS 64
#define AUDIT 128
#define HOUR 3600000LL
#define MAX_AGE 4000
#define SPEC_TTL (3*HOUR)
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
    const char *gate;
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
    int direction;
    uint64_t setups;
    // Track the result of an independent, delayed 60-second quote observation.
    Time probe_at, probe_filled;
    int probe_side;
    double probe_entry, probe_funding, mean_net;
    int observed, positive;
} Signal;
typedef struct {
    double units, basis, entry_fee, peak_move, accrued, trade_net;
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
} Entry;
typedef struct {
    Pair pairs[NPAIR];
    Limits cfg;
    Time now, start;
    bool connected, online, halted, liquidating, incomplete;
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
