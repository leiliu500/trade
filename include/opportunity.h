#ifndef OPPORTUNITY_H
#define OPPORTUNITY_H
#include <stdbool.h>
#include <stdint.h>
#define OP_CAP 128
typedef struct { int64_t ts; double mid; } OpPoint;
typedef struct {
    OpPoint points[OP_CAP];
    int count, next, kind;
    bool ready;
    double momentum_5, momentum_30, efficiency_30, range_120, breakout_60, recovery;
    double required_move, range_coverage;
    double volatility_30, momentum_threshold, breakout_threshold, recovery_threshold;
    uint64_t candidates, cost_blocked;
    int64_t last_sample, last_signal;
} Opportunity;
/* Research observations only. These functions never submit or queue an order. */
void opportunity_reset(Opportunity *o);
int opportunity_update(Opportunity *o,int64_t ts,double bid,double ask,double fee_bps,double slip_bps);
const char *opportunity_name(int kind);
#endif
