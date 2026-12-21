#include "flux.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static unsigned checks;
#define CHECK(x)                                                                                   \
  do {                                                                                             \
    if (!(x)) {                                                                                    \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);                                 \
      return 1;                                                                                    \
    }                                                                                              \
    checks++;                                                                                      \
  } while (0)
static void drain(void) {
  Event v;
  while (event_pop(&v)) {
  }
}
static void init(Engine *e) {
  Config c;
  config_default(&c);
  engine_init(e, &c, 100000);
  drain();
  atomic_store(&runtime.storage_failed, 0);
  atomic_store(&runtime.events.dropped, 0);
  runtime.proposal_ready = false;
  runtime.proposal_mask = 0;
}
static void quote(Engine *e, int m, double price, uint64_t t) {
  engine_quote(e, m, price, price * 1.0001, 1000, 100, t, t);
}
static void eval(Evaluation *v, unsigned n, double net, double bps) {
  *v = (Evaluation){.n = n, .net = net, .bps = n * bps, .bps_sq = n * bps * bps};
}
static void intent(Engine *e, int a, int m, uint64_t due) {
  Position *p = &e->agent[a].lane[0].pos[m];
  AssetTrial *t = &e->research.trial[a][m];
  p->pending = 1;
  p->due_ms = due;
  e->research.position[a][0][m] = (PositionInfo){
      .trial_id = t->id, .policy_version = t->version[0], .intent_ms = due - 75, .notional = 500};
}
int main(void) {
  Engine e;
  init(&e);
  quote(&e, 0, 100, 100000);
  CHECK(e.ticks == 1);
  engine_disconnect(&e);
  quote(&e, 0, 100, 100001);
  CHECK(e.research.quote_interval_ms[0].n == 0);
  quote(&e, 0, 100, 100002);
  CHECK(e.research.quote_interval_ms[0].n == 1);
  engine_quote(&e, 0, NAN, 101, 1, 1, 100001, 100001);
  engine_quote(&e, 0, 101, 100, 1, 1, 100001, 100001);
  engine_quote(&e, 0, 100, 101, 1, 1, 100000, 106000);
  CHECK(e.invalid == 3);
  quote(&e, 0, 100, 99999);
  CHECK(e.duplicates == 1);
  const char *fixture = "{\"channel\":\"ticker\",\"type\":\"snapshot\",\"data\":[{\"symbol\":\"PF_"
                        "ETHUSD\",\"bid\":2000,\"ask\":2001,\"bid_qty\":100,\"ask_qty\":100,"
                        "\"timestamp\":\"2026-12-21T00:00:00.000Z\"}]}";
  CHECK(feed_parse(&e, fixture, strlen(fixture), 1797811200000ULL) == 0);
  CHECK(e.market[1].mid == 2000.5);
  const char *bad[] = {"null",
                       "true",
                       "[]",
                       "{}",
                       "12.5",
                       "-1",
                       "0",
                       "253402300800000",
                       "\"\"",
                       "\"2026-02-30T00:00:00Z\"",
                       "\"2025-02-29T00:00:00Z\"",
                       "\"2026-12-21T00:00:60Z\"",
                       "\"2026-12-21T00:00:00.1e2Z\"",
                       "\"2026-12-21T00:00:00.Z\"",
                       "\"2026-12-21T00:00:00.1234567890Z\"",
                       "\"2026-12-21T00:00:00Zbad\"",
                       "\"2026-12-21T00:00:00Z\\u0000bad\""};
  for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
    init(&e);
    char packet[512];
    snprintf(packet, sizeof(packet),
             "{\"channel\":\"ticker\",\"data\":[{\"symbol\":\"PF_XBTUSD\",\"bid\":100,\"ask\":101,"
             "\"bid_qty\":100,\"ask_qty\":100,\"timestamp\":%s}]}",
             bad[i]);
    CHECK(feed_parse(&e, packet, strlen(packet), 1797811200000ULL) == 0);
    CHECK(e.ticks == 0);
    CHECK(e.invalid == 1);
  }
  init(&e);
  const char *malformed = "{\"channel\":\"ticker\",\"data\":[null,true,[],42]}";
  CHECK(feed_parse(&e, malformed, strlen(malformed), 100000) == 0);
  CHECK(e.invalid == 4);
  CHECK(feed_parse(&e, "{}garbage", 9, 100000) == -1);
  CHECK(feed_parse(&e, NULL, 0, 100000) == -1);
  const char *fraction =
      "{\"channel\":\"ticker\",\"data\":[{\"symbol\":\"PF_XBTUSD\",\"bid\":100,\"ask\":101,\"bid_"
      "qty\":100,\"ask_qty\":100,\"timestamp\":\"2026-12-21T00:00:00.123456789Z\"}]}";
  CHECK(feed_parse(&e, fraction, strlen(fraction), 1797811200123ULL) == 0);
  CHECK(e.market[0].quote_ms == 1797811200123ULL);
  init(&e);
  for (int i = 0; i < 100; i++) {
    for (int m = 0; m < MARKETS; m++) {
      quote(&e, m, 100 + i * .001, 100000 + (uint64_t)i * 1000);
      int owners = 0;
      for (int a = 0; a < AGENTS; a++) {
        Position *p = &e.agent[a].lane[0].pos[m];
        owners += p->side != 0 || p->pending != 0;
      }
      CHECK(owners <= 1);
    }
    drain();
  }
  CHECK(e.agent[0].lane[1].stats.entries > 0);
  CHECK(e.agent[1].lane[1].stats.entries > 0);
  CHECK(e.agent[2].lane[1].stats.entries > 0);
  unsigned entries = 0;
  for (int a = 0; a < AGENTS; a++)
    entries += (unsigned)e.agent[a].lane[0].stats.entries;
  CHECK(entries > 0);
  CHECK(e.agent[3].lane[0].stats.entries == 0);
  CHECK(fabs(e.agent[0].last_signal[0] - e.agent[0].last_signal[1]) > .001);
  for (int a = 0; a < AGENTS; a++)
    for (int m = 0; m < MARKETS; m++)
      if (e.agent[a].lane[0].pos[m].side) {
        CHECK(e.agent[a].lane[0].pos[m].entry * e.agent[a].lane[0].pos[m].qty <= 50.000001);
        CHECK(e.research.position[a][0][m].exploration);
      }
  engine_close_all(&e, "test_end");
  double total = e.cfg.capital;
  for (int a = 0; a < AGENTS; a++) {
    Stats *s = &e.agent[a].lane[0].stats;
    total += s->net;
    CHECK(fabs(s->net - (s->gross - s->fees - s->funding)) < 1e-8);
    CHECK(s->entries == s->closed);
  }
  CHECK(fabs(total - e.equity) < 1e-8);
  init(&e);
  for (int i = 0; i < 10; i++)
    quote(&e, 0, 100, 100000 + (uint64_t)i * 1000);
  intent(&e, 0, 0, 109075);
  Position *p = &e.agent[0].lane[0].pos[0];
  quote(&e, 0, 100, 109050);
  CHECK(p->pending == 1 && p->side == 0);
  quote(&e, 0, 100, 109100);
  CHECK(p->side == 1 && !p->pending);
  CHECK(fabs(e.agent[0].lane[0].stats.fees - .25) < 1e-8);
  CHECK(e.research.fill_delay_ms.n == 1);
  CHECK(e.research.fill_delay_ms.total == 100);
  quote(&e, 0, 100.5, 110100);
  CHECK(e.agent[0].lane[0].stats.closed == 1);
  CHECK(e.agent[0].lane[0].stats.net > 0);
  CHECK(e.research.trial[0][0].eval[0].n == 1);
  init(&e);
  quote(&e, 0, 100, 100000);
  intent(&e, 0, 0, 100100);
  quote(&e, 0, 100, 106000);
  CHECK(e.agent[0].lane[0].stats.entries == 0);
  CHECK(!e.agent[0].lane[0].pos[0].pending);
  engine_trade(&e, 0, 1, 1, 10, 106000);
  double flow = e.market[0].flow;
  engine_trade(&e, 0, 1, -1, 10, 106000);
  CHECK(e.market[0].flow == flow);
  engine_maintenance(&e, 112001);
  CHECK(!e.market[0].valid);
  init(&e);
  e.agent[0].lane[0].stats.net = -201;
  quote(&e, 0, 100, 100000);
  CHECK(e.halted);
  for (int i = 0; i < 50; i++) {
    quote(&e, 0, 100 + i, 101000 + (uint64_t)i * 1000);
  }
  CHECK(e.agent[0].lane[0].stats.entries == 0);
  init(&e);
  atomic_store(&runtime.storage_failed, 1);
  engine_maintenance(&e, 100001);
  CHECK(e.halted);
  atomic_store(&runtime.storage_failed, 0);
  init(&e);
  for (int i = 0; i < EVENTS + 1; i++)
    engine_event(&e, 0, 0, 0, "test", "queue_capacity", 0, 0, 0, 0, 0);
  CHECK(e.halted);
  CHECK(atomic_load(&runtime.events.dropped) > 0);
  drain();
  json_object *policy =
      json_tokener_parse("{\"btc\":[0.5,0.3,0.2],\"eth\":[0.4,0.3,0.3],\"sol\":[0.2,0.5,0.3]}");
  double weights[MARKETS][3];
  CHECK(ai_validate(policy, weights));
  json_object_put(policy);
  policy = json_tokener_parse("{\"btc\":[2,-1,0],\"eth\":[0,0,1],\"sol\":[0,0,1]}");
  CHECK(!ai_validate(policy, weights));
  json_object_put(policy);
  CHECK(!ai_validate(NULL, weights));
  init(&e);
  AssetTrial *t = &e.research.trial[0][1];
  uint64_t other = e.research.trial[0][0].id;
  eval(&t->eval[1], 30, 3, 10);
  e.agent[0].lane[1].stats.max_dd = 500; /* Lifetime drawdown must not poison a new trial. */
  engine_maintenance(&e, 3700001);
  CHECK(e.promotions == 0);
  CHECK(e.policy.trial[0][1].phase == 1);
  CHECK(e.policy.trial[0][1].incumbent == 0);
  eval(&t->eval[1], 30, 3, 10);
  engine_maintenance(&e, 7300002);
  CHECK(e.promotions == 1);
  CHECK(e.policy.trial[0][1].incumbent == 1);
  CHECK(t->threshold[0] == .26);
  CHECK(t->eval[1].n == 0);
  CHECK(t->eval[1].max_dd == 0);
  CHECK(t->started_ms == 7300002);
  CHECK(e.research.trial[0][0].id == other);
  CHECK(e.research.trial[0][0].threshold[0] == .26);
  init(&e);
  t = &e.research.trial[0][0];
  eval(&t->eval[1], 29, 3, 10);
  engine_maintenance(&e, 3700001);
  CHECK(e.promotions == 0);
  init(&e);
  t = &e.research.trial[0][0];
  eval(&t->eval[1], 30, 3, 10);
  t->eval[1].max_dd = 51;
  engine_maintenance(&e, 3700001);
  CHECK(e.promotions == 0);
  CHECK(t->eval[1].max_dd == 0);
  init(&e);
  t = &e.research.trial[0][0];
  eval(&t->eval[1], 30, -3, -10);
  engine_maintenance(&e, 3700001);
  CHECK(e.promotions == 0);
  init(&e);
  runtime.proposal_ready = true;
  runtime.proposal_ms = 100000;
  for (int m = 0; m < MARKETS; m++) {
    runtime.proposed_weights[m][0] = .5;
    runtime.proposed_weights[m][1] = .3;
    runtime.proposed_weights[m][2] = .2;
  }
  runtime.proposed_weights[0][0] = NAN;
  CHECK(!research_stage_ai(&e, runtime.proposed_weights, 100000));
  runtime.proposed_weights[0][0] = .5;
  e.agent[3].lane[0].pos[0].side = 1;
  runtime_publish(&e);
  CHECK(e.research.staged_ai == 2);
  CHECK(e.research.trial[3][0].settling);
  CHECK(!research_can_enter(&e, 3, 0, 0));
  e.agent[3].lane[0].pos[0].side = 0;
  runtime_publish(&e);
  CHECK(!e.research.trial[3][0].settling);
  CHECK(e.ai_revision == 0);
  CHECK(e.research.staged_ai == 3);
  CHECK(e.research.ai[0].active);
  CHECK(e.ai_weights[0][0] == 0);
  CHECK(!research_can_enter(&e, 3, 0, 0));
  CHECK(research_can_enter(&e, 3, 1, 0));
  CHECK(!research_stage_ai(&e, runtime.proposed_weights, 100000));
  t = &e.research.trial[3][0];
  eval(&t->eval[1], 30, 3, 10);
  eval(&t->eval[2], 30, -3, -10);
  engine_maintenance(&e, 3700001);
  CHECK(e.ai_revision == 0);
  CHECK(e.policy.trial[3][0].phase == 1);
  eval(&t->eval[1], 30, 3, 10);
  eval(&t->eval[2], 30, -3, -10);
  engine_maintenance(&e, 7300002);
  CHECK(e.ai_revision == 1);
  CHECK(e.ai_weights[0][0] == .5);
  CHECK(research_can_enter(&e, 3, 0, 0));
  CHECK(!e.research.ai[0].active);
  CHECK(e.research.ai[1].active);
  t = &e.research.trial[3][1];
  eval(&t->eval[1], 30, -3, -10);
  eval(&t->eval[2], 30, -2, -8);
  engine_maintenance(&e, 7300003);
  CHECK(e.research.rejected_ai == 1);
  CHECK(!research_can_enter(&e, 3, 0, 1));
  init(&e);
  EdgeBucket *bucket = &e.policy.calibration[0][0][0].all;
  e.policy.calibration[0][0][0].last_exit_ms = e.now_ms;
  bucket->count = 30;
  bucket->sum = 300;
  bucket->sum_sq = 3000;
  double mean, lower;
  unsigned n;
  CHECK(research_edge(&e, 0, 0, .6, &mean, &lower, &n));
  CHECK(mean == 10 && lower == 10 && n == 30);
  bool exploration;
  CHECK(research_notional(&e, 0, 0, .6, &exploration) == 500 && !exploration);
  CHECK(research_notional(&e, 0, 1, .6, &exploration) == 50 && exploration);
  e.research.exploration_losses = 25;
  CHECK(research_notional(&e,0,1,.6,&exploration)==50);
  e.budget.losses[1]=budget_limit(&e);
  CHECK(research_notional(&e, 0, 1, .6, &exploration) == 0);
  CHECK(research_notional(&e, 0, 0, .6, &exploration) == 500);
  init(&e);
  engine_trade(&e, 0, 100, 1, 1, 100000);
  engine_trade(&e, 0, 1, -1, 2, 100000);
  quote(&e, 0, 100, 100000);
  CHECK(e.policy.feature[0].volume_flow > .97);
  CHECK(e.market[0].flow < 0); /* Count-flow differs from signed volume. */
  CHECK(e.policy.feature[1].volume_flow == 0);
  engine_trade(&e, 0, 1e15, 1, 3, 100001);
  CHECK(e.policy.feature[0].total_fast == 101);
  quote(&e, 0, 100, 400000);
  CHECK(fabs(e.policy.feature[0].volume_flow) < .000001);
  init(&e);
  for (int m = 0; m < MARKETS; m++) {
    quote(&e, m, 100 + m * 10, 100000);
    e.policy.feature[m].quotes = 30;
    e.policy.feature[m].volume_flow = .6;
    e.policy.feature[m].pressure = .3;
  }
  double local[3][3];
  for (unsigned p = 0; p < POLICIES; p++)
    for (int a = 0; a < 3; a++)
      local[p][a] = policy_signal(&e, a, 1, p);
  e.market[0].mid = 1e8;
  e.market[0].fast = 1e9;
  e.market[0].slow = 1;
  e.policy.feature[0].volume_flow = -1;
  e.market[2].mid = 1;
  e.market[2].fast = 1e9;
  for (unsigned p = 0; p < POLICIES; p++)
    for (int a = 0; a < 3; a++)
      CHECK(local[p][a] == policy_signal(&e, a, 1, p));
  init(&e);
  e.now_ms = 200000;
  Position *shadow = &e.agent[0].lane[1].pos[0];
  *shadow = (Position){.side = 1, .entry = 100, .qty = 1, .fee = .05, .opened_ms = 100000};
  e.policy.meta[0][1][0] = (ExecutionMeta){.tracked = true, .policy = 1, .signal = .6};
  policy_record_close(&e, 0, 1, 0, .25, 100, "profit_target");
  bucket = &e.policy.calibration[0][0][1].all;
  CHECK(bucket->count == 1 && bucket->sum == 25);
  policy_record_close(&e, 0, 1, 0, 1, 100, "profit_target");
  CHECK(bucket->count == 1); /* Duplicate/overlapping outcomes are excluded. */
  shadow->opened_ms = 200001;
  e.now_ms = 300000;
  policy_record_close(&e, 0, 1, 0, 1, 100, "replay_end");
  CHECK(bucket->count == 1); /* A forced liquidation is not a strategy label. */
  policy_record_close(&e, 0, 1, 0, -.15, 100, "protective_stop");
  CHECK(bucket->count == 2 && fabs(bucket->sum - 10) < 1e-9);
  CHECK(e.policy.calibration[1][0][1].all.count == 0);
  CHECK(e.policy.calibration[0][1][1].all.count == 0);
  e.policy.meta[0][1][0].policy = 2;
  CHECK(policy_horizon(&e, 0, 1, 0) == 1350000);
  init(&e);
  e.agent[0].lane[0].stats.net = -123;
  e.agent[0].lane[0].stats.entries = 9;
  e.agent[0].lane[0].pos[0] = (Position){.side = 1, .qty = .01, .entry = 50000};
  e.halted = true;
  EngineV7 legacy;
  memcpy(&legacy, &e, sizeof(legacy));
  Config cfg = e.cfg;
  Engine restored;
  CHECK(engine_restore_blob(&restored, 7, &legacy, sizeof(legacy), &cfg));
  CHECK(restored.halted);
  CHECK(restored.agent[0].lane[0].stats.net == -123);
  CHECK(restored.agent[0].lane[0].pos[0].qty == .01);
  CHECK(restored.research.position[0][0][0].policy_version == 0);
  CHECK(memcmp(&restored, &legacy, sizeof(legacy)) == 0);
  CHECK(!engine_restore_blob(&restored, 6, &legacy, sizeof(legacy), &cfg));
  cfg.capital = 20000;
  CHECK(!engine_restore_blob(&restored, 7, &legacy, sizeof(legacy), &cfg));
  cfg = e.cfg;
  e.research.exploration_losses = 25.2;
  EngineV8 v8;
  memcpy(&v8, &e, sizeof(v8));
  CHECK(engine_restore_blob(&restored, 8, &v8, sizeof(v8), &cfg));
  CHECK(memcmp(&restored, &v8, sizeof(v8)) == 0);
  CHECK(restored.research.exploration_losses == 25.2);
  CHECK(!restored.policy.trial[0][0].initialized);
  EngineV9 v9;
  memcpy(&v9,&e,sizeof(v9));
  CHECK(engine_restore_blob(&restored,9,&v9,sizeof(v9),&cfg));
  CHECK(memcmp(&restored,&v9,sizeof(v9))==0);
  CHECK(restored.research.exploration_losses==25.2);
  CHECK(budget_remaining(&restored,0)==5);
  e.budget.losses[1]=3.25;
  CHECK(engine_restore_blob(&restored, STATE_VERSION, &e, sizeof(e), &cfg));
  CHECK(restored.budget.losses[1]==3.25);
  CHECK(restored.budget.renew_ms[1]==e.budget.renew_ms[1]);
  CHECK(restored.research.next_version == e.research.next_version);
  init(&e);
  Event event = {.at_ms = 1, .lane = 0, .side = 1, .agent = 0, .market = 0};
  json_object *json = event_json(&event), *value;
  CHECK(json_object_object_get_ex(json, "lane", &value));
  CHECK(json_object_is_type(value, json_type_int));
  json_object_put(json);
  uint64_t now = wall_ms();
  for (int m = 0; m < MARKETS; m++)
    e.market[m] = (Market){.valid = true, .recv_ms = now};
  runtime_publish(&e);
  runtime.ai_enabled = true;
  runtime.memory_status = -1;
  bool healthy = true;
  json = runtime_json(&healthy);
  CHECK(!healthy);
  json_object_put(json);
  runtime.memory_status = 1;
  runtime.memory_checked_ms = now;
  json = runtime_json(&healthy);
  CHECK(healthy);
  json_object_put(json);
  e.market[1].valid = false;
  runtime_publish(&e);
  json = runtime_json(&healthy);
  CHECK(!healthy);
  json_object_put(json);
  runtime.ai_enabled = false;
  init(&e);
  json_object *memory = json_tokener_parse(
      "{\"completed_trades\":[{\"symbol\":\"PF_XBTUSD\",\"secret_marker\":\"foreign_data\"},{"
      "\"symbol\":\"PF_ETHUSD\",\"net\":1}],\"performance_by_asset\":[],\"previous_reviews\":[{"
      "\"symbol\":\"PF_SOLUSD\",\"summary\":\"foreign_review\"}]}");
  json_object *input = ai_asset_input(&e, memory, 1);
  const char *serialized = json_object_to_json_string_ext(input, JSON_C_TO_STRING_PLAIN);
  CHECK(strstr(serialized, "PF_ETHUSD") != NULL);
  CHECK(strstr(serialized, "PF_XBTUSD") == NULL);
  CHECK(strstr(serialized, "PF_SOLUSD") == NULL);
  CHECK(strstr(serialized, "foreign_data") == NULL);
  CHECK(strstr(serialized, "foreign_review") == NULL);
  json_object_put(input);
  json_object_put(memory);
  policy = json_tokener_parse("{\"weights\":[0.5,0.3,0.2],\"summary\":\"ETH-only fixture\"}");
  double own_weights[3];
  CHECK(ai_validate_asset(policy, own_weights));
  json_object_put(policy);
  policy = json_tokener_parse("{\"weights\":[0.5,0.3,0.4],\"summary\":\"invalid\"}");
  CHECK(!ai_validate_asset(policy, own_weights));
  json_object_put(policy);
  CHECK(!ai_validate_asset(NULL, own_weights));
  e.agent[3].lane[0].pos[0].side = 1;
  CHECK(research_stage_ai_asset(&e, own_weights, 1, e.now_ms));
  CHECK(e.research.ai[1].active && !e.research.ai[0].active && !e.research.ai[2].active);
  CHECK(!research_stage_ai_asset(&e, own_weights, 0, e.now_ms));
  init(&e);
  t = &e.research.trial[1][2];
  eval(&t->eval[1], 30, 3, 10);
  eval(&t->eval[2], 30, -2, -8);
  engine_maintenance(&e, 3700001);
  CHECK(e.policy.trial[1][2].phase == 1 && e.promotions == 0);
  eval(&t->eval[1], 30, -3, -10);
  eval(&t->eval[2], 30, -2, -8);
  engine_maintenance(&e, 7300002);
  CHECK(e.promotions == 0 && e.policy.trial[1][2].incumbent == 0);
  CHECK(e.policy.trial[1][2].candidate == 2);
  CHECK(e.policy.trial[1][2].rejected[1] == 1);
  init(&e);
  e.policy.trial[0][0].incumbent = 1;
  e.policy.trial[0][0].previous_incumbent = 0;
  e.policy.trial[0][0].incumbent_outcomes.net = -21;
  e.research.exploration_losses = 25.2;
  engine_maintenance(&e, 200000);
  CHECK(e.rollbacks == 1 && e.policy.trial[0][0].incumbent == 0);
  CHECK(e.research.exploration_losses == 25.2);
  init(&e);
  for (int target = 0; target < MARKETS; target++) {
    for (int m = 0; m < MARKETS; m++) {
      quote(&e, m, 100 + m * 10, 200000 + target * 1000);
      e.policy.feature[m].quotes = 30;
      e.policy.feature[m].volume_flow = .4;
    }
    double expected[3][3];
    for (unsigned policy = 0; policy < POLICIES; policy++)
      for (int a = 0; a < 3; a++)
        expected[policy][a] = policy_signal(&e, a, target, policy);
    for (int m = 0; m < MARKETS; m++)
      if (m != target) {
        e.market[m].fast = 1e9;
        e.market[m].slow = 1;
        e.policy.feature[m].volume_flow = -1;
      }
    for (unsigned policy = 0; policy < POLICIES; policy++)
      for (int a = 0; a < 3; a++)
        CHECK(expected[policy][a] == policy_signal(&e, a, target, policy));
  }
  init(&e);
  quote(&e, 0, 100, 100000);
  shadow = &e.agent[0].lane[1].pos[0];
  *shadow = (Position){.side = 1,
                       .entry = 100,
                       .qty = 1,
                       .fee = .05,
                       .opened_ms = 100000,
                       .accrued_ms = 100000,
                       .stop_bps = 18,
                       .target_bps = 30};
  e.policy.meta[0][1][0] = (ExecutionMeta){.tracked = true, .policy = 1, .signal = .6};
  e.research.position[0][1][0] = (PositionInfo){.policy_version = e.research.trial[0][0].version[1],
                                                .trial_id = e.research.trial[0][0].id};
  quote(&e, 0, 100.5, 101000);
  bucket = &e.policy.calibration[0][0][1].all;
  CHECK(bucket->count == 1);
  Event observed;
  double observed_net = 0;
  bool found_exit = false;
  while (event_pop(&observed))
    if (observed.agent == 0 && observed.lane == 1 && !strcmp(observed.kind, "exit")) {
      observed_net = observed.net;
      found_exit = true;
    }
  CHECK(found_exit && fabs(bucket->sum - observed_net * 100) < 1e-9);
  CHECK(bucket->sum > 38 && bucket->sum < 40); /* Fees, spread/slippage and funding charged. */
  /* Old fixed-horizon labels cannot authorize new size. */
  e.research.edge[0][0][1][1].count = 64;
  e.research.edge[0][0][1][1].sum = 6400;
  e.research.exploration_losses = 25;
  e.budget.losses[0]=5;
  CHECK(research_notional(&e, 0, 0, .6, &exploration) == 0);
  init(&e);
  e.research.exploration_losses=25.2;
  CHECK(budget_limit(&e)==5);
  CHECK(research_notional(&e,0,0,.6,&exploration)==50 && exploration);
  CHECK(!research_can_enter(&e,3,0,0)); /* No AI-validation bypass. */
  e.research.position[0][0][0].exploration=true;
  research_close(&e,0,0,0,-.4,50);
  CHECK(fabs(e.budget.losses[0]-.4)<1e-9);
  CHECK(fabs(e.research.exploration_losses-25.6)<1e-9);
  CHECK(e.budget.losses[1]==0 && e.budget.losses[2]==0);
  research_close(&e,0,0,0,.2,50);
  CHECK(fabs(e.budget.losses[0]-.4)<1e-9); /* Wins do not refill risk allowance. */
  research_close(&e,0,1,0,-100,500);
  CHECK(fabs(e.budget.losses[0]-.4)<1e-9); /* Shadow losses do not spend champion allowance. */
  e.budget.losses[0]=5;
  CHECK(research_notional(&e,0,0,.6,&exploration)==0);
  CHECK(research_notional(&e,0,1,.6,&exploration)==50);
  budget_entry(&e,1);
  CHECK(e.budget.entries[1]==1 && e.budget.entries[0]==0);
  uint64_t renewal=e.budget.renew_ms[0];
  e.now_ms=renewal-1;budget_advance(&e);
  CHECK(budget_remaining(&e,0)==0);
  e.halted=true;
  e.now_ms=renewal;drain();budget_advance(&e);
  CHECK(budget_remaining(&e,0)==5);
  CHECK(e.budget.renew_ms[0]==renewal+EXPLORATION_PERIOD_MS);
  CHECK(e.budget.entries[1]==0);
  CHECK(e.halted);
  CHECK(fabs(e.research.exploration_losses-25.6)<1e-9);
  unsigned renewals=0;
  while(event_pop(&observed)) renewals+=!strcmp(observed.kind,"exploration_renewed");
  CHECK(renewals==3);
  budget_advance(&e);CHECK(!event_pop(&observed));
  budget_close(&e,0,-.3);
  CHECK(fabs(e.budget.losses[0]-.3)<1e-9);
  e.now_ms=100001;budget_advance(&e);
  CHECK(fabs(e.budget.losses[0]-.3)<1e-9); /* Backwards clock grants nothing. */
  e.now_ms=renewal+EXPLORATION_PERIOD_MS*4+123;budget_advance(&e);
  CHECK(budget_remaining(&e,0)==5); /* Missed windows do not accumulate allowance. */
  CHECK(e.budget.renew_ms[0]==renewal+EXPLORATION_PERIOD_MS*5);
  CHECK(e.halted);
  cfg=e.cfg;
  CHECK(engine_restore_blob(&restored,STATE_VERSION,&e,sizeof(e),&cfg));
  CHECK(restored.halted && restored.budget.renew_ms[0]==e.budget.renew_ms[0]);
  init(&e);
  intent(&e,0,0,100075);
  e.research.position[0][0][0].exploration=true;
  e.budget.losses[0]=5;
  quote(&e,0,100,100100);
  CHECK(!e.agent[0].lane[0].pos[0].pending && !e.agent[0].lane[0].pos[0].side);
  char fixture_path[] = "/tmp/flux-replay-test-XXXXXX";
  int fixture_fd = mkstemp(fixture_path);
  CHECK(fixture_fd >= 0);
  FILE *fixture_file = fdopen(fixture_fd, "w"), *replay_output = tmpfile();
  CHECK(fixture_file && replay_output);
  fputs("{\"recv_ms\":1000,\"payload\":{}}\n", fixture_file);
  fclose(fixture_file);
  fflush(stdout);
  int saved_stdout = dup(STDOUT_FILENO);
  CHECK(saved_stdout >= 0);
  CHECK(dup2(fileno(replay_output), STDOUT_FILENO) >= 0);
  int replay_result = replay_run(&e, fixture_path);
  fflush(stdout);
  CHECK(dup2(saved_stdout, STDOUT_FILENO) >= 0);
  close(saved_stdout);
  fclose(replay_output);
  unlink(fixture_path);
  CHECK(replay_result == 0);
  CHECK(e.started_ms == 1000 && e.research.started_ms == 1000);
  CHECK(e.research.trial[0][0].started_ms == 1000);
  char packet[100];
  uint64_t received;
  record_enqueue("{\"x\":1}", 7, 123);
  CHECK(record_pop(packet, sizeof(packet), &received));
  CHECK(received == 123 && !strcmp(packet, "{\"x\":1}"));
  CHECK(!record_pop(packet, sizeof(packet), &received));
  printf("PASS: %u checks: parsing, accounting, risk, allocation, calibration, AI trials, "
         "migration, health\n",
         checks);
  return 0;
}
