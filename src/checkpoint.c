#include "flux.h"
#include <stddef.h>
#include <string.h>
_Static_assert(offsetof(Engine, research) == sizeof(EngineV7),
               "v7 checkpoint prefix must remain unchanged");
_Static_assert(offsetof(Engine, policy) == sizeof(EngineV8),
               "v8 checkpoint prefix must remain unchanged");
_Static_assert(offsetof(Engine, budget) == sizeof(EngineV9), "v9 checkpoint prefix must remain unchanged");
static bool same_config(const Config *a, const Config *b) {
  return a->capital == b->capital && a->notional == b->notional && a->fee_bps == b->fee_bps &&
         a->slip_bps == b->slip_bps && a->max_spread_bps == b->max_spread_bps &&
         a->drawdown_pct == b->drawdown_pct && a->warmup_ms == b->warmup_ms &&
         a->cooldown_ms == b->cooldown_ms && a->max_hold_ms == b->max_hold_ms &&
         a->fill_delay_ms == b->fill_delay_ms;
}
bool engine_restore_blob(Engine *e, int version, const void *data, size_t size, const Config *cfg) {
  if (!data ||
      !((version == 7 && size == sizeof(EngineV7)) || (version == 8 && size == sizeof(EngineV8)) ||
        (version == 9 && size == sizeof(EngineV9)) || (version == STATE_VERSION && size == sizeof(Engine))))
    return false;
  Config saved;
  memcpy(&saved, data, sizeof(saved));
  if (!same_config(&saved, cfg))
    return false;
  memset(e, 0, sizeof(*e));
  memcpy(e, data, size);
  if (version == 7)
    research_init(e);
  if (version < 9)
    policy_init(e);
  if (version < STATE_VERSION)
    budget_init(e);
  return true;
}
