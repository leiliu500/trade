#include "flux.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Offline only: reconstruct decision-time features with the production C core.
 * Input is the public market capture; no database or model calls are made. */
int main(int argc, char **argv) {
  if (argc != 3) {
    fprintf(stderr, "Usage: audit-entry-features capture.jsonl cutoff_ms\n");
    return 2;
  }
  FILE *f = fopen(argv[1], "r");
  if (!f)
    return 1;
  uint64_t cutoff = strtoull(argv[2], NULL, 10), previous = 0, samples[MARKETS] = {0};
  Config cfg;
  config_default(&cfg);
  if (!config_load(&cfg, "config/paper.json")) {
    fclose(f);
    return 1;
  }
  Engine e;
  char *line = NULL;
  size_t cap = 0;
  unsigned long rows = 0;
  int rc = 0;
  puts("at_ms,symbol,bid,ask,flow,pressure,stretch,trend,vol,impulse,s0,s1,s2");
  while (getline(&line, &cap, f) >= 0) {
    json_object *row = json_tokener_parse(line), *at, *payload;
    if (!row || !json_object_object_get_ex(row, "recv_ms", &at) ||
        !json_object_object_get_ex(row, "payload", &payload)) {
      if (row)
        json_object_put(row);
      rc = 1;
      break;
    }
    int64_t timestamp = json_object_get_int64(at);
    if (timestamp <= 0 || (uint64_t)timestamp < previous) {
      json_object_put(row);
      rc = 1;
      break;
    }
    uint64_t t = (uint64_t)timestamp;
    if (t > cutoff) {
      json_object_put(row);
      break;
    }
    if (!previous)
      engine_init(&e, &cfg, t);
    previous = t;
    const char *packet = json_object_to_json_string_ext(payload, JSON_C_TO_STRING_PLAIN);
    feed_parse(&e, packet, strlen(packet), t);
    engine_maintenance(&e, t);
    for (int m = 0; m < MARKETS; m++) {
      const Market *k = &e.market[m];
      if (k->samples == samples[m])
        continue;
      samples[m] = k->samples;
      printf("%llu,%s,%.12g,%.12g,%.12g,%.12g,%.12g,%.12g,%.12g,%.12g,%.12g,%.12g,%.12g\n",
             (unsigned long long)t, symbols[m], k->bid, k->ask, k->flow, k->pressure, k->stretch,
             (k->fast - k->slow) / k->mid * 10000, sqrt(k->variance), k->impulse,
             e.agent[0].last_signal[m], e.agent[1].last_signal[m], e.agent[2].last_signal[m]);
      rows++;
    }
    Event event;
    while (event_pop(&event)) {
    }
    json_object_put(row);
  }
  if (ferror(f) || ferror(stdout))
    rc = 1;
  free(line);
  fclose(f);
  fprintf(stderr, "Reconstructed %lu quote features; status=%s\n", rows,
          rc ? "failed" : "complete");
  return rc;
}
