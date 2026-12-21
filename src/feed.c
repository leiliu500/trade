#include "flux.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static const char *str(json_object *o, const char *k) {
  json_object *v;
  if (!json_object_object_get_ex(o, k, &v) || !json_object_is_type(v, json_type_string))
    return "";
  return json_object_get_string(v);
}
static double num(json_object *o, const char *k) {
  json_object *v;
  if (!json_object_object_get_ex(o, k, &v))
    return NAN;
  if (!json_object_is_type(v, json_type_double) && !json_object_is_type(v, json_type_int))
    return NAN;
  return json_object_get_double(v);
}
static int market_id(const char *s) {
  for (int i = 0; i < MARKETS; i++)
    if (!strcmp(s, symbols[i]))
      return i;
  return -1;
}
/* Strict UTC timestamps: reject null, type coercion, invalid dates and suffixes. */
static uint64_t timestamp(json_object *o, const char *k) {
  json_object *v = NULL;
  if (!json_object_is_type(o, json_type_object) || !json_object_object_get_ex(o, k, &v) || !v)
    return 0;
  if (json_object_is_type(v, json_type_int)) {
    int64_t n = json_object_get_int64(v);
    return n > 0 && n <= 253402300799999LL ? (uint64_t)n : 0;
  }
  if (!json_object_is_type(v, json_type_string))
    return 0;
  const char *s = json_object_get_string(v);
  size_t len = (size_t)json_object_get_string_len(v);
  if (!s || len < 20 || len > 40 || strlen(s) != len)
    return 0;
  for (size_t i = 0; i < 19; i++) {
    char sep = i == 4 || i == 7 ? '-' : i == 10 ? 'T' : i == 13 || i == 16 ? ':' : 0;
    if (sep ? s[i] != sep : (s[i] < '0' || s[i] > '9'))
      return 0;
  }
  struct tm tm = {0};
  char *end = strptime(s, "%Y-%m-%dT%H:%M:%S", &tm);
  if (!end || end != s + 19 || tm.tm_sec > 59)
    return 0;
  unsigned millis = 0, digits = 0;
  if (*end == '.') {
    end++;
    while (*end >= '0' && *end <= '9') {
      if (digits < 3)
        millis = millis * 10 + (unsigned)(*end - '0');
      digits++;
      end++;
    }
    if (!digits || digits > 9)
      return 0;
    while (digits++ < 3)
      millis *= 10;
  }
  if (end[0] != 'Z' || end[1] != 0)
    return 0;
  struct tm expected = tm, roundtrip;
  time_t seconds = timegm(&tm);
  if (seconds <= 0 || !gmtime_r(&seconds, &roundtrip) || expected.tm_year != roundtrip.tm_year ||
      expected.tm_mon != roundtrip.tm_mon || expected.tm_mday != roundtrip.tm_mday ||
      expected.tm_hour != roundtrip.tm_hour || expected.tm_min != roundtrip.tm_min ||
      expected.tm_sec != roundtrip.tm_sec)
    return 0;
  return (uint64_t)seconds * 1000 + millis;
}
static void ticker(Engine *e, json_object *v, bool unified, uint64_t recv) {
  int m = market_id(str(v, unified ? "symbol" : "product_id"));
  if (m < 0)
    return;
  uint64_t at = timestamp(v, unified ? "timestamp" : "time");
  if (!at) {
    e->invalid++;
    return;
  }
  if (!unified) {
    double funding = num(v, "relative_funding_rate");
    if (isfinite(funding) && fabs(funding) < .1) {
      e->market[m].funding = funding;
      e->market[m].funding_ms = recv;
    }
  }
  engine_quote(e, m, num(v, "bid"), num(v, "ask"), num(v, unified ? "bid_qty" : "bid_size"),
               num(v, unified ? "ask_qty" : "ask_size"), at, recv);
}
static void trade(Engine *e, json_object *v, bool unified, uint64_t recv) {
  int m = market_id(str(v, unified ? "symbol" : "product_id"));
  double id = num(v, unified ? "trade_id" : "seq");
  uint64_t at = timestamp(v, unified ? "timestamp" : "time");
  if (!isfinite(id) || id < 1 || id > 9e15 || !at || at > recv || recv - at > 5000)
    return;
  const char *s = str(v, "side");
  engine_trade(e, m, num(v, "qty"),
               !strcmp(s, "buy")    ? 1
               : !strcmp(s, "sell") ? -1
                                    : 0,
               (uint64_t)id, at);
}
static int parse_packet(Engine *e, const char *data, size_t len, uint64_t recv) {
  if (!data || !len || len > 1024 * 1024) {
    e->invalid++;
    return -1;
  }
  json_tokener *tok = json_tokener_new();
  json_object *o = json_tokener_parse_ex(tok, data, (int)len);
  bool ok = json_tokener_get_error(tok) == json_tokener_success;
  size_t used = json_tokener_get_parse_end(tok);
  while (used < len &&
         (data[used] == ' ' || data[used] == '\n' || data[used] == '\r' || data[used] == '\t'))
    used++;
  ok = ok && used == len;
  json_tokener_free(tok);
  if (!ok || !o || !json_object_is_type(o, json_type_object)) {
    if (o)
      json_object_put(o);
    e->invalid++;
    return -1;
  }
  if (runtime.recording)
    record_enqueue(data, len, recv);
  e->now_ms = recv;
  const char *channel = str(o, "channel"), *feed = str(o, "feed"), *type = str(o, "type");
  json_object *arr, *success;
  int rc = 0;
  if (json_object_object_get_ex(o, "success", &success) && !json_object_get_boolean(success)) {
    snprintf(e->status, sizeof(e->status), "Subscription error: %.90s", str(o, "error"));
    rc = -2;
  } else if (!strcmp(str(o, "event"), "subscribed_failed")) {
    strcpy(e->status, "Kraken subscription failed");
    rc = -2;
  } else if (!strcmp(feed, "ticker"))
    ticker(e, o, false, recv);
  else if (!strcmp(feed, "trade"))
    trade(e, o, false, recv);
  else if ((!strcmp(channel, "ticker") || !strcmp(channel, "trade")) &&
           json_object_object_get_ex(o, "data", &arr) &&
           json_object_is_type(arr, json_type_array)) {
    for (size_t i = 0; i < json_object_array_length(arr); i++) {
      json_object *v = json_object_array_get_idx(arr, i);
      if (!json_object_is_type(v, json_type_object)) {
        e->invalid++;
        continue;
      }
      if (!strcmp(channel, "ticker"))
        ticker(e, v, true, recv);
      else if (strcmp(type, "snapshot"))
        trade(e, v, true, recv);
    }
  }
  json_object_put(o);
  return rc;
}
int feed_parse(Engine *e, const char *data, size_t len, uint64_t recv) {
  uint64_t start = mono_ns();
  int result = parse_packet(e, data, len, recv);
  histogram_add(&e->research.ingest_ns, mono_ns() - start);
  return result;
}
int replay_run(Engine *e, const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) {
    perror(path);
    return 1;
  }
  char *line = NULL;
  size_t cap = 0;
  ssize_t n;
  uint64_t previous = 0;
  int rc = 0;
  while ((n = getline(&line, &cap, f)) >= 0) {
    json_object *row = json_tokener_parse(line), *payload, *at;
    if (!row || !json_object_object_get_ex(row, "recv_ms", &at) ||
        !json_object_object_get_ex(row, "payload", &payload)) {
      if (row)
        json_object_put(row);
      rc = 1;
      break;
    }
    uint64_t t = (uint64_t)json_object_get_int64(at);
    if (!t || t < previous) {
      json_object_put(row);
      rc = 1;
      break;
    }
    if (!previous) {
      Config cfg = e->cfg;
      engine_init(e, &cfg, t);
    }
    previous = t;
    const char *p = json_object_to_json_string_ext(payload, JSON_C_TO_STRING_PLAIN);
    feed_parse(e, p, strlen(p), t);
    engine_maintenance(e, t);
    json_object_put(row);
    Event ev;
    while (event_pop(&ev)) {
    }
  }
  free(line);
  fclose(f);
  engine_close_all(e, "replay_end");
  json_object *out = engine_json(e);
  puts(json_object_to_json_string_ext(out, JSON_C_TO_STRING_PRETTY));
  json_object_put(out);
  return rc;
}
