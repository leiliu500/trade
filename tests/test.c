#include "flux.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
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
  CHECK(e.promotions == 1);
  CHECK(t->threshold[0] == .18);
  CHECK(t->eval[1].n == 0);
  CHECK(t->eval[1].max_dd == 0);
  CHECK(t->started_ms == 3700001);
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
  CHECK(e.research.staged_ai == 0);
  CHECK(e.research.trial[3][0].settling);
  CHECK(!research_can_enter(&e, 3, 0, 0));
  e.agent[3].lane[0].pos[0].side = 0;
  runtime_publish(&e);
  CHECK(!e.research.trial[3][0].settling);
  CHECK(e.ai_revision == 0);
  CHECK(e.research.staged_ai == 1);
  CHECK(e.research.ai[0].active);
  CHECK(e.ai_weights[0][0] == 0);
  CHECK(!research_can_enter(&e, 3, 0, 0));
  CHECK(research_can_enter(&e, 3, 1, 0));
  CHECK(!research_stage_ai(&e, runtime.proposed_weights, 100000));
  t = &e.research.trial[3][0];
  eval(&t->eval[1], 30, 3, 10);
  eval(&t->eval[2], 30, -3, -10);
  engine_maintenance(&e, 3700001);
  CHECK(e.ai_revision == 1);
  CHECK(e.ai_weights[0][0] == .5);
  CHECK(research_can_enter(&e, 3, 0, 0));
  CHECK(!e.research.ai[0].active);
  CHECK(e.research.ai[1].active);
  t = &e.research.trial[3][1];
  eval(&t->eval[1], 30, -3, -10);
  eval(&t->eval[2], 30, -2, -8);
  engine_maintenance(&e, 3700002);
  CHECK(e.research.rejected_ai == 1);
  CHECK(!research_can_enter(&e, 3, 0, 1));
  init(&e);
  EdgeBucket *bucket = &e.research.edge[0][0][1][1];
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
  CHECK(research_notional(&e, 0, 1, .6, &exploration) == 0);
  CHECK(research_notional(&e, 0, 0, .6, &exploration) == 500);
  init(&e);
  quote(&e, 0, 100, 100000);
  e.agent[0].last_signal[0] = .6;
  research_observe(&e, 0);
  /* Inject a precisely defined observation, then settle after its horizon. */
  memset(e.research.observations, 0, sizeof(e.research.observations));
  Observation *o = &e.research.observations[0][0];
  *o = (Observation){
      .start_ms = 100000, .due_ms = 100000 + engine_horizon(&e, 0), .bid = 100, .ask = 100.01};
  o->signal[0] = .6;
  o->version[0] = e.research.trial[0][0].version[0];
  e.now_ms = o->due_ms;
  e.market[0].bid = 100.5;
  e.market[0].ask = 100.51;
  research_observe(&e, 0);
  bucket = &e.research.edge[0][0][1][1];
  CHECK(bucket->count == 1);
  CHECK(bucket->sum > 30 && bucket->sum < 40);
  o = &e.research.observations[0][1];
  *o = (Observation){.start_ms = 100001, .due_ms = e.now_ms, .bid = 100, .ask = 100.01};
  o->signal[0] = .6;
  o->version[0] = 1;
  research_observe(&e, 0);
  CHECK(bucket->count == 1); /* Do not count overlapping labels as independent evidence. */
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
  CHECK(engine_restore_blob(&restored, STATE_VERSION, &e, sizeof(e), &cfg));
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
