#include "flux.h"
#include <math.h>
#include <string.h>

double budget_limit(const Engine *e) {
  return e->cfg.capital * .0005; /* $5 per asset at $10,000 paper capital. */
}

void budget_init(Engine *e) {
  memset(&e->budget, 0, sizeof(e->budget));
  e->budget.started_ms = e->now_ms;
  for (int m = 0; m < MARKETS; m++)
    e->budget.renew_ms[m] = e->now_ms + EXPLORATION_PERIOD_MS;
}

void budget_advance(Engine *e) {
  for (int m = 0; m < MARKETS; m++) {
    uint64_t next = e->budget.renew_ms[m];
    if (!next || e->now_ms < next)
      continue;
    /* Fixed windows anchored at activation: no rollover bonus at midnight,
       restart refill, accumulation of unused allowance, or backwards-clock reset. */
    uint64_t periods = (e->now_ms - next) / EXPLORATION_PERIOD_MS + 1;
    e->budget.renew_ms[m] += periods * EXPLORATION_PERIOD_MS;
    e->budget.losses[m] = 0;
    e->budget.entries[m] = 0;
    engine_event(e, -1, 0, m, "exploration_renewed",
                 "Asset paper exploration allowance renewed; lifetime losses retained",
                 0, 0, 0, 0, 0);
  }
}

double budget_remaining(const Engine *e, int m) {
  return m >= 0 && m < MARKETS ? fmax(0, budget_limit(e) - e->budget.losses[m]) : 0;
}

void budget_close(Engine *e, int m, double net) {
  budget_advance(e);
  e->budget.losses[m] += fmax(0, -net);
}

void budget_entry(Engine *e, int m) {
  budget_advance(e);
  e->budget.entries[m]++;
}
