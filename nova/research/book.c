#include "research.h"

const char *const r_asset[N_GROUPS] = {"BTC", "ETH", "SOL", "SPY", "QQQ"};
const char *const r_strategy[N_GROUPS] = {"BTC-P1", "ETH-P1", "SOL-P1", "SPY-1", "QQQ-1"};

void r_init(RBook *b, int asset, double capital) {
  *b = (RBook){.asset = asset, .peak = capital};
  r_wait(b, "Waiting for data");
}

void r_wait(RBook *b, const char *message) {
  b->pending_ms = 0;
  snprintf(b->reason, sizeof(b->reason), "%s", message);
}

void r_skip(RBook *b, const char *message, bool gap) {
  b->gaps += gap;
  b->marked = false;
  b->nmetrics = 0;
  r_wait(b, message);
}

bool r_observe(RBook *b, uint64_t at) {
  if (!at || at <= b->at) return false;
  if (b->at && at - b->at > 180000) {
    b->pending_ms = 0;
    if (b->asset < SPY || b->at / R_DAY == at / R_DAY) {
      ++b->gaps;
      if (b->pos.at) b->uncertain = true;
    }
  }
  b->at = at;
  ++b->samples;
  b->nmetrics = 0;
  return true;
}

void r_metric(RBook *b, const char *name, double value) {
  if (b->nmetrics >= R_METRICS) return;
  RMetric *m = &b->metrics[b->nmetrics++];
  snprintf(m->name, sizeof(m->name), "%s", name);
  m->value = value;
  m->boolean = false;
}

void r_flag(RBook *b, const char *name, bool value) {
  if (b->nmetrics >= R_METRICS) return;
  r_metric(b, name, value);
  b->metrics[b->nmetrics - 1].boolean = true;
}

void r_mark(RBook *b, const RCosts *c, double net) {
  b->marked = true;
  b->open_net = net;
  double value = c->capital + b->results.net + net;
  b->peak = fmax(b->peak, value);
  b->drawdown = fmax(b->drawdown, 1 - value / b->peak);
  if (b->drawdown >= .10 - 1e-12) b->halted = true;
}

void r_close(RBook *b, const RCosts *c, const char *reason, RStats result) {
  RPosition *p = &b->pos;
  result.net = result.gross + result.funding - result.fees + result.adjustment;
  result.closed = 1;
  result.wins = result.net > 0;
  memmove(b->recent + 1, b->recent, (R_RECENT - 1) * sizeof(RTrade));
  RTrade *t = b->recent;
  *t = (RTrade){.opened = p->at, .at = b->at, .qty = p->size, .result = result};
  memcpy(t->instrument, p->instrument, sizeof(t->instrument));
  snprintf(t->reason, sizeof(t->reason), "%s", reason);
  RStats *s = &b->results;
  ++s->closed;
  s->wins += result.wins;
  s->net += result.net;
  s->gross += result.gross;
  s->fees += result.fees;
  s->funding += result.funding;
  s->adjustment += result.adjustment;
  r_wait(b, reason);
  *p = (RPosition){0};
  r_mark(b, c, 0);
  b->marked = false;
}
