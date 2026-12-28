#ifndef NOVA_RESEARCH_H
#define NOVA_RESEARCH_H

#include "nova.h"
#include <math.h>
#include <sqlite3.h>
#include <stdio.h>
#include <string.h>

#define R_HOUR 3600000ULL
#define R_DAY (24 * R_HOUR)
#define R_WINDOW 168
#define R_CAP 0.005
#define R_MAX_QUOTES 24000
#define R_VERSION 1
#define R_RECENT 10
#define R_TEXT 384
#define R_METRICS 48
enum { BTC, ETH, SOL, SPY, QQQ };
extern const char *const r_asset[N_GROUPS];
extern const char *const r_strategy[N_GROUPS];

typedef struct {
  double capital, crypto_size, fee, slip, option_fee;
} RCosts;
typedef struct {
  int64_t closed, wins;
  double net, gross, fees, funding, adjustment;
} RStats;
typedef struct {
  uint64_t opened, at;
  double qty;
  RStats result;
  char instrument[R_TEXT], reason[112];
} RTrade;
typedef struct {
  char name[40];
  double value;
  bool boolean;
} RMetric;
typedef struct {
  unsigned count;
  char symbols[4][24]; /* short put, long put, optional short and long call */
  double credit;
} RSpread;
typedef struct {
  unsigned count;
  RSpread spreads[3];
} RBasket;
typedef struct {
  uint64_t at, intent_ms;
  double size, qty;
  char instrument[R_TEXT], exit[112];
  RBasket basket;
  int side;
  double entry, fill, index, stop, margin, fees, funding;
  uint64_t accrued, hour;
  unsigned pay, receive, normal;
  bool reduced, partial;
  RStats realized;
} RPosition;
typedef struct {
  uint64_t at;
  double oi;
} RInterest;
typedef struct {
  int asset;
  uint64_t at, samples, gaps, next_entry, pending_ms, pending_hour;
  int pending_side;
  RBasket pending;
  RPosition pos;
  RStats results;
  RTrade recent[R_RECENT];
  RInterest interest[150];
  unsigned interest_count, alarm, nmetrics;
  bool halted, marked, uncertain;
  double peak, drawdown, open_net;
  char reason[144];
  RMetric metrics[R_METRICS];
} RBook;

/* Versioned native, pointer-free checkpoint in the private research volume.
   No trading account checkpoint or database connection is shared. */
typedef struct {
  unsigned version;
  RCosts costs;
  uint64_t start, end;
  RStats anchor[N_GROUPS], baseline[N_GROUPS];
  RBook books[N_GROUPS];
} RRun;

typedef struct {
  uint64_t at;
  double rate, usd;
} RRate;
typedef struct {
  uint64_t at;
  double mark, index, oi, bid, ask, bs, as, sigma;
  RRate rates[R_WINDOW];
  bool network_ok;
  json_object *risk; /* borrowed ETH levels and upgrade status */
} RPerp;
typedef struct {
  char symbol[24];
  uint64_t at, day;
  bool put;
  double strike, bid, ask, bs, as, delta, gamma, theta, vega, iv;
} ROption;
typedef struct {
  uint64_t at;
  bool entry_ok;
  unsigned count;
  ROption *quotes;
} RChain;

void r_init(RBook *b, int asset, double capital);
void r_wait(RBook *b, const char *message);
void r_skip(RBook *b, const char *message, bool gap);
bool r_observe(RBook *b, uint64_t at);
void r_metric(RBook *b, const char *name, double value);
void r_flag(RBook *b, const char *name, bool value);
void r_mark(RBook *b, const RCosts *c, double net);
void r_close(RBook *b, const RCosts *c, const char *reason, RStats result);
double r_headroom(int side, double entry, double stop, double boundary);
bool r_perp(RBook *b, const RCosts *c, const RPerp *q);
bool r_options(RBook *b, const RCosts *c, const RChain *chain);
bool r_contract(const char *asset, const char *symbol, json_object *snapshot, ROption *out);
bool r_funding(RPerp *q, json_object *rates, uint64_t hour);
bool r_collect(RBook *b, const RCosts *c, json_object *session);
bool r_replay_tick(RBook *b, const RCosts *c, json_object *row);
json_object *r_engine(void);
double r_number(json_object *o, const char *key);
bool r_baseline(RRun *run, json_object *state, uint64_t now);
json_object *r_report(const RRun *run);
json_object *r_book_json(const RBook *b, const RCosts *c);
bool r_restore(sqlite3 *db, RRun *run);
bool r_save(sqlite3 *db, const RRun *run);
#endif
