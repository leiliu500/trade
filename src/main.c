#include "flux.h"
#include <curl/curl.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>
static void stop(int n) {
  (void)n;
  atomic_store(&runtime.stop, true);
}
static int benchmark(void) {
  Config c;
  config_default(&c);
  Engine e;
  engine_init(&e, &c, 100000);
  /* Benchmark the enabled engine, including paper position management. */
  uint64_t begin = mono_ns();
  for (unsigned i = 0; i < 1000000; i++) {
    double p = 100 + ((i % 100) * .001);
    engine_quote(&e, 0, p, p + .01, 100, 100, 100000 + i, 100000 + i);
  }
  uint64_t total = mono_ns() - begin;
  printf("{\"iterations\":1000000,\"mean_quote_decision_ns\":%.1f,\"max_"
         "observed_ns\":%llu,\"scope\":\"in-memory indicators and risk; no "
         "network, parsing, AI or exchange fill\"}\n",
         (double)total / 1000000, (unsigned long long)e.latency_max_ns);
  return 0;
}
int main(int argc, char **argv) {
  if (argc == 2 && !strcmp(argv[1], "memory-check")) {
    const char *url = getenv("FLUX_DATABASE_URL");
    if (!url)
      return 2;
    PGconn *db = PQconnectdb(url);
    json_object *memory = NULL;
    bool ok = ai_read_memory(db, &memory);
    PQfinish(db);
    if (!ok) {
      fprintf(stderr, "AI memory check failed\n");
      return 1;
    }
    json_object *trades, *assets, *reviews;
    json_object_object_get_ex(memory, "completed_trades", &trades);
    json_object_object_get_ex(memory, "performance_by_asset", &assets);
    json_object_object_get_ex(memory, "previous_reviews", &reviews);
    printf(
        "{\"complete\":true,\"completed_trade_rows\":%zu,\"asset_rows\":%zu,\"review_rows\":%zu}\n",
        json_object_array_length(trades), json_object_array_length(assets),
        json_object_array_length(reviews));
    json_object_put(memory);
    return 0;
  }
  if (argc == 3 && !strcmp(argv[1], "export")) {
    const char *db = getenv("FLUX_DATABASE_URL");
    if (!db)
      return 2;
    snprintf(runtime.database_url, sizeof(runtime.database_url), "%s", db);
    return record_export(argv[2]);
  }
  if (argc < 2) {
    fprintf(stderr, "Usage: flux paper [seconds] | replay file.jsonl | bench\n");
    return 2;
  }
  if (!strcmp(argv[1], "bench"))
    return benchmark();
  if (strcmp(argv[1], "paper") && strcmp(argv[1], "replay")) {
    fprintf(stderr, "Live execution is not enabled; supported modes: paper, "
                    "replay, bench\n");
    return 2;
  }
  Config c;
  config_default(&c);
  const char *config = getenv("FLUX_CONFIG");
  if (!config_load(&c, config ? config : "config/paper.json")) {
    fprintf(stderr, "Invalid configuration\n");
    return 2;
  }
  Engine e;
  engine_init(&e, &c, wall_ms());
  if (!strcmp(argv[1], "replay")) {
    if (argc != 3)
      return 2;
    return replay_run(&e, argv[2]);
  }
  const char *db = getenv("FLUX_DATABASE_URL"), *model = getenv("OPENAI_MODEL");
  if (!db || !db[0]) {
    fprintf(stderr, "FLUX_DATABASE_URL is required\n");
    return 2;
  }
  snprintf(runtime.database_url, sizeof(runtime.database_url), "%s", db);
  snprintf(runtime.model, sizeof(runtime.model), "%s", model ? model : "gpt-6.1-terra");
  strcpy(runtime.ai_status, "Waiting for warmup");
  char lockpath[300];
  snprintf(lockpath, sizeof(lockpath), "/tmp/flux-account.lock");
  int lock = open(lockpath, O_CREAT | O_RDWR, 0600);
  if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB)) {
    fprintf(stderr, "Cannot acquire exclusive account lock\n");
    return 1;
  }
  if (!storage_restore(&e)) {
    close(lock);
    return 1;
  }
  signal(SIGINT, stop);
  signal(SIGTERM, stop);
  signal(SIGPIPE, SIG_IGN);
  curl_global_init(CURL_GLOBAL_DEFAULT);
  runtime.recording = true;
  runtime_publish(&e);
  pthread_t storage, http, ai;
  if (pthread_create(&storage, NULL, storage_worker, NULL) ||
      pthread_create(&http, NULL, http_worker, NULL) ||
      pthread_create(&ai, NULL, ai_worker, NULL)) {
    fprintf(stderr, "Worker startup failed\n");
    return 1;
  }
  unsigned seconds = argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 0;
  int rc = stream_run(&e, seconds);
  atomic_store(&runtime.workers_stop, true);
  pthread_join(storage, NULL);
  pthread_join(http, NULL);
  pthread_join(ai, NULL);
  curl_global_cleanup();
  close(lock);
  return rc;
}
