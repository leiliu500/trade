#ifndef ENGINE_H
#define ENGINE_H
#include <stdbool.h>
#include <stdint.h>
#include "opportunity.h"
#define ASSETS 2
#define HISTORY 300
#define LOG_CAP 128
typedef struct {
    double capital, fee_bps, slippage_bps, max_position_usd, risk_pct;
    double max_spread_bps, edge_buffer_bps, stop_bps, take_bps, max_drawdown_pct;
    int warmup_seconds, max_hold_seconds, cooldown_seconds, stale_ms, decision_ms, fill_latency_ms;
} Config;
typedef struct {
    double bid, ask, bid_qty, ask_qty;
    int64_t ts;
} Quote;
typedef struct {
    char symbol[12], gate[64];
    Quote quote;
    double buy_volume, sell_volume, last_mid, fast, slow, variance;
    double flow, pressure, drift_bps, spread_bps, edge_bps, score;
    double buy_fast, sell_fast, buy_slow, sell_slow, flow_slow, flow_alignment;
    double response_sum, response_mass, quote_response;
    double micro_fast_bps, micro_slow_bps, micro_signal, drift_slow_bps, drift_agreement;
    double freshness, cost_bps, coverage;
    int64_t flow_clock, last_flow_event, response_clock;
    Opportunity opportunity;
    double qty, entry, entry_fees, high, realized, fees;
    int samples, pending; /* 1 buy, -1 sell; execution is on a later tick */
    int64_t pending_at, opened_at, cooldown_until, last_trade_id, warmup_since;
    char pending_reason[48];
    bool was_fresh;
} Market;
typedef struct {
    uint64_t seq;
    int64_t ts;
    int asset;
    char side[8], reason[48];
    double qty, price, fee, pnl;
} Fill;
typedef struct {
    uint64_t seq;
    int64_t ts;
    char kind[24], message[160];
} Event;
typedef struct { int64_t ts; double equity, realized, drawdown; } Point;
typedef struct {
    Config config;
    Market markets[ASSETS];
    double cash, equity, peak, max_drawdown, realized, fees, gross_profit, gross_loss;
    double trade_pnl[ASSETS];
    int closed, wins;
    bool connected, exchange_online, halted;
    int64_t now, last_step;
    uint64_t fill_seq, event_seq;
    Fill fills[LOG_CAP];
    Event events[LOG_CAP];
    Point history[HISTORY];
    int history_count, history_next;
    uint64_t steps, last_ns, max_ns, total_ns;
} Engine;
Config config_default(void);
bool config_load(Config *c);
void engine_init(Engine *e, Config c);
void engine_event(Engine *e, const char *kind, const char *message);
bool engine_quote(Engine *e, int asset, Quote q);
void engine_trade(Engine *e, int asset, double qty, bool buy);
void engine_trade_at(Engine *e, int asset, double qty, bool buy, int64_t received_ms);
void engine_disconnect(Engine *e);
void engine_step(Engine *e, int64_t now);
double engine_liquidation(const Engine *e, int asset);
int market_index(const char *symbol);
#endif
