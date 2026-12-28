#include "lottery.h"
#include <curl/curl.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static json_object *field(json_object *o, const char *key) {
  return json_object_is_type(o, json_type_object) ? json_object_object_get(o, key) : NULL;
}

static bool same_date(json_object *o, int date) {
  json_object *v = field(o, "DrawDate");
  if (!json_object_is_type(v, json_type_string)) return false;
  char prefix[32];
  snprintf(prefix, sizeof(prefix), "%04d-%02d-%02dT", date/10000, date/100%100, date%100);
  return !strncmp(json_object_get_string(v), prefix, strlen(prefix));
}

static int64_t dollars(json_object *o, const char *key) {
  json_object *v = field(o, key);
  if (!json_object_is_type(v, json_type_int) && !json_object_is_type(v, json_type_double))
    return 0;
  double x = json_object_get_double(v);
  return x > 0 && x < 1e12 && x == floor(x) ? (int64_t)x : 0;
}

bool l_parse(const LGame *g, json_object *data, LSchedule when, LDraw *draw) {
  json_object *id = field(data, "DrawGameId"), *next = field(data, "NextDraw");
  json_object *last = field(data, "MostRecentDraw"), *numbers = field(last, "WinningNumbers");
  if (!json_object_is_type(id, json_type_int) || json_object_get_int(id) != g->feed_id ||
      !same_date(next, when.date) || !same_date(last, when.previous_date) ||
      !json_object_is_type(numbers, json_type_object) || json_object_object_length(numbers) != 6)
    return false;
  LDraw parsed = {.date = when.date, .previous_date = when.previous_date,
                  .jackpot = dollars(next, "JackpotAmount"),
                  .cash = dollars(next, "EstimatedCashValue")};
  if (parsed.cash > parsed.jackpot) parsed.cash = 0;
  for (int i = 0; i < 6; ++i) {
    char key[] = {(char)('0'+i), 0};
    json_object *item = field(numbers, key), *special = field(item, "IsSpecial");
    json_object *value = field(item, "Number");
    if (!json_object_is_type(special, json_type_boolean) ||
        !!json_object_get_boolean(special) != (i == 5) ||
        !json_object_is_type(value, json_type_string)) return false;
    const char *str = json_object_get_string(value);
    int length = json_object_get_string_len(value);
    if (length < 1 || length > 2 || strspn(str, "0123456789") != (size_t)length) return false;
    int n = atoi(str);
    if (i == 5) parsed.previous.bonus = n;
    else {
      int j = i;
      while (j && parsed.previous.main[j-1] > n) {
        parsed.previous.main[j] = parsed.previous.main[j-1];
        --j;
      }
      parsed.previous.main[j] = n;
    }
  }
  if (!l_valid(g, &parsed.previous)) return false;
  *draw = parsed;
  return true;
}

typedef struct {
  char *bytes;
  size_t size;
} Response;

static size_t receive(void *data, size_t size, size_t n, void *arg) {
  Response *r = arg;
  if (!size || n > (512*1024 - r->size) / size) return 0;
  size_t len = size * n;
  char *buf = realloc(r->bytes, r->size + len + 1);
  if (!buf) return 0;
  memcpy(buf + r->size, data, len);
  r->size += len;
  buf[r->size] = 0;
  r->bytes = buf;
  return len;
}

/* A public read-only request. Do not use the authenticated trading client. */
bool l_fetch(const LGame *g, time_t now, LDraw *draw) {
  CURL *curl = curl_easy_init();
  if (!curl) return false;
  char url[160];
  snprintf(url, sizeof(url), "https://www.calottery.com/api/DrawGameApi/"
           "DrawGamePastDrawResults/%d/1/20", g->feed_id);
  Response r = {0};
  curl_easy_setopt(curl, CURLOPT_URL, url);
  curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &r);
  CURLcode rc = curl_easy_perform(curl);
  long code = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
  curl_easy_cleanup(curl);
  json_object *data = rc == CURLE_OK && code == 200 && r.bytes ? json_tokener_parse(r.bytes) : NULL;
  free(r.bytes);
  bool ok = l_parse(g, data, l_schedule(g, now), draw);
  json_object_put(data);
  return ok;
}

/* Only the HTTP worker starts and joins this short-lived thread. Never wait
   for a network response on the dashboard or trading event loop. */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t worker;
static bool started, busy;
static LDraw cache[L_GAMES];
static time_t checked[L_GAMES];

static bool due(int i, time_t now) {
  bool current = cache[i].date == l_schedule(l_games[i], now).date && cache[i].jackpot > 0;
  return now < checked[i] || now - checked[i] >= (current ? 3600 : 60);
}

static void *refresh(void *arg) {
  (void)arg;
  for (int i = 0; i < L_GAMES; ++i) {
    time_t now = time(NULL);
    if (!due(i, now)) continue;
    LDraw draw;
    bool ok = l_fetch(l_games[i], now, &draw);
    pthread_mutex_lock(&lock);
    if (ok) cache[i] = draw;
    checked[i] = now;
    pthread_mutex_unlock(&lock);
  }
  pthread_mutex_lock(&lock);
  busy = false;
  pthread_mutex_unlock(&lock);
  return NULL;
}

json_object *l_dashboard(void) {
  time_t now = time(NULL);
  LDraw draws[L_GAMES];
  pthread_mutex_lock(&lock);
  memcpy(draws, cache, sizeof(draws));
  for (int i = 0; !busy && i < L_GAMES; ++i) {
    if (!due(i, now)) continue;
    if (started) pthread_join(worker, NULL); /* already released lock, done */
    busy = started = pthread_create(&worker, NULL, refresh, NULL) == 0;
    break;
  }
  pthread_mutex_unlock(&lock);
  return l_report(now, draws);
}

void l_shutdown(void) {
  if (started) pthread_join(worker, NULL);
  started = false;
}
