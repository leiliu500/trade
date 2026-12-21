#include "flux.h"
#include <curl/curl.h>
#include <libpq-fe.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
typedef struct {
  char data[65536];
  size_t used;
} Response;
static size_t receive(void *p, size_t size, size_t n, void *ctx) {
  Response *r = ctx;
  size_t bytes = size * n;
  if (bytes >= sizeof(r->data) - r->used)
    return 0;
  memcpy(r->data + r->used, p, bytes);
  r->used += bytes;
  r->data[r->used] = 0;
  return bytes;
}
static char *read_skill(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return NULL;
  char *s = calloc(8193, 1);
  if (s)
    fread(s, 1, 8192, f);
  fclose(f);
  return s;
}
bool ai_validate(json_object *o, double weights[MARKETS][3]) {
  if (!o || !json_object_is_type(o, json_type_object))
    return false;
  const char *keys[] = {"btc", "eth", "sol"};
  double tmp[MARKETS][3];
  for (int m = 0; m < MARKETS; m++) {
    json_object *v;
    if (!json_object_object_get_ex(o, keys[m], &v) || !json_object_is_type(v, json_type_array) ||
        json_object_array_length(v) != 3)
      return false;
    double sum = 0;
    for (int i = 0; i < 3; i++) {
      json_object *x = json_object_array_get_idx(v, (size_t)i);
      if (!json_object_is_type(x, json_type_double) && !json_object_is_type(x, json_type_int))
        return false;
      double n = json_object_get_double(x);
      if (!isfinite(n) || n < 0 || n > 1)
        return false;
      tmp[m][i] = n;
      sum += n;
    }
    if (fabs(sum - 1) > .001)
      return false;
  }
  memcpy(weights, tmp, sizeof(tmp));
  return true;
}
/* Read-only memory tool: bounded recent execution outcomes, never credentials.
 */
bool ai_read_memory(PGconn *db, json_object **out) {
  *out = NULL;
  if (!db || PQstatus(db) != CONNECTION_OK)
    return false;
  json_object *memory = json_object_new_object();
  const char *names[] = {"completed_trades", "previous_reviews", "performance_by_asset"};
  /* JSONB numeric equality accepts both historic 0.0 and new integer 0. */
  const char *queries[] = {
      "SELECT payload FROM flux_events WHERE payload @> '{\"kind\":\"exit\",\"lane\":0}'::jsonb "
      "ORDER BY id DESC LIMIT 24",
      "SELECT payload FROM flux_reviews ORDER BY id DESC LIMIT 3",
      "SELECT "
      "jsonb_build_object('agent',payload->>'agent','symbol',payload->>'symbol','closed',count(*),'"
      "net',sum((payload->>'net')::double precision)) FROM flux_events WHERE payload @> "
      "'{\"kind\":\"exit\",\"lane\":0}'::jsonb GROUP BY payload->>'agent',payload->>'symbol'"};
  PGresult *begin = PQexec(db, "BEGIN READ ONLY ISOLATION LEVEL REPEATABLE READ");
  bool ok = begin && PQresultStatus(begin) == PGRES_COMMAND_OK;
  PQclear(begin);
  for (int q = 0; ok && q < 3; q++) {
    PGresult *r = PQexec(db, queries[q]);
    ok = r && PQresultStatus(r) == PGRES_TUPLES_OK;
    json_object *arr = json_object_new_array();
    if (ok)
      for (int i = 0; i < PQntuples(r); i++) {
        json_object *row = json_tokener_parse(PQgetvalue(r, i, 0));
        if (!row || !json_object_is_type(row, json_type_object)) {
          if (row)
            json_object_put(row);
          ok = false;
          break;
        }
        json_object_array_add(arr, row);
      }
    PQclear(r);
    json_object_object_add(memory, names[q], arr);
  }
  PGresult *end = PQexec(db, ok ? "COMMIT" : "ROLLBACK");
  ok = ok && end && PQresultStatus(end) == PGRES_COMMAND_OK;
  PQclear(end);
  if (!ok) {
    json_object_put(memory);
    return false;
  }
  json_object_object_add(memory, "complete", json_object_new_boolean(true));
  *out = memory;
  return true;
}
static bool memory_tool(json_object **out) {
  PGconn *db = PQconnectdb(runtime.database_url);
  bool ok = ai_read_memory(db, out);
  PQfinish(db);
  pthread_mutex_lock(&runtime.mu);
  runtime.memory_status = ok ? 1 : -1;
  runtime.memory_checked_ms = wall_ms();
  if (ok) {
    json_object *rows;
    json_object_object_get_ex(*out, "completed_trades", &rows);
    runtime.memory_trades = json_object_array_length(rows);
    json_object_object_get_ex(*out, "performance_by_asset", &rows);
    runtime.memory_assets = json_object_array_length(rows);
  } else {
    runtime.memory_errors++;
    snprintf(runtime.ai_status, sizeof(runtime.ai_status),
             "AI memory unavailable; model review skipped");
  }
  pthread_mutex_unlock(&runtime.mu);
  if (!ok)
    fprintf(stderr, "AI memory query failed; no partial memory or model request accepted\n");
  return ok;
}
static void review_save(json_object *policy, uint64_t at) {
  PGconn *db = PQconnectdb(runtime.database_url);
  if (PQstatus(db) == CONNECTION_OK) {
    json_object_object_add(policy, "at_ms", json_object_new_int64((int64_t)at));
    json_object_object_add(policy, "model", json_object_new_string(runtime.model));
    char ts[32];
    snprintf(ts, sizeof(ts), "%llu", (unsigned long long)at);
    const char *values[] = {ts, json_object_to_json_string_ext(policy, JSON_C_TO_STRING_PLAIN)};
    PGresult *r =
        PQexecParams(db, "INSERT INTO flux_reviews(at_ms,payload) VALUES($1::bigint,$2::jsonb)", 2,
                     NULL, values, NULL, NULL, 0);
    if (!r || PQresultStatus(r) != PGRES_COMMAND_OK)
      atomic_store(&runtime.storage_failed, 1);
    PQclear(r);
  } else
    atomic_store(&runtime.storage_failed, 1);
  PQfinish(db);
}
static const char *output_text(json_object *root) {
  json_object *out, *content, *text;
  if (!json_object_object_get_ex(root, "output", &out) ||
      !json_object_is_type(out, json_type_array))
    return NULL;
  for (size_t i = 0; i < json_object_array_length(out); i++) {
    json_object *item = json_object_array_get_idx(out, i);
    if (!json_object_object_get_ex(item, "content", &content) ||
        !json_object_is_type(content, json_type_array))
      continue;
    for (size_t j = 0; j < json_object_array_length(content); j++) {
      json_object *part = json_object_array_get_idx(content, j);
      if (json_object_object_get_ex(part, "text", &text) &&
          json_object_is_type(text, json_type_string))
        return json_object_get_string(text);
    }
  }
  return NULL;
}
void *ai_worker(void *arg) {
  (void)arg;
  const char *key = getenv("OPENAI_API_KEY");
  if (!key || !key[0]) {
    pthread_mutex_lock(&runtime.mu);
    strcpy(runtime.ai_status, "Disabled: OPENAI_API_KEY not configured");
    pthread_mutex_unlock(&runtime.mu);
    return NULL;
  }
  pthread_mutex_lock(&runtime.mu);
  runtime.ai_enabled = true;
  pthread_mutex_unlock(&runtime.mu);
  char *skill = read_skill("skills/ai-policy.md"), *knowledge = read_skill("knowledge/markets.md");
  if (!skill || !knowledge) {
    free(skill);
    free(knowledge);
    pthread_mutex_lock(&runtime.mu);
    strcpy(runtime.ai_status, "Disabled: missing skill or knowledge");
    pthread_mutex_unlock(&runtime.mu);
    return NULL;
  }
  uint64_t next = wall_ms() + 30000;
  while (!atomic_load(&runtime.workers_stop)) {
    if (wall_ms() < next) {
      usleep(200000);
      continue;
    }
    next = wall_ms() + 600000;
    Engine e;
    pthread_mutex_lock(&runtime.mu);
    e = runtime.snapshot;
    strcpy(runtime.ai_status, "Reviewing market state and execution memory");
    pthread_mutex_unlock(&runtime.mu);
    if (e.ticks < 30) {
      next = wall_ms() + 30000;
      continue;
    }
    json_object *memory = NULL;
    if (!memory_tool(&memory)) {
      next = wall_ms() + 60000;
      continue;
    }
    if (research_ai_busy(&e)) {
      json_object_put(memory);
      pthread_mutex_lock(&runtime.mu);
      snprintf(runtime.ai_status, sizeof(runtime.ai_status),
               "Frozen AI shadow trial collecting future outcomes; memory healthy");
      pthread_mutex_unlock(&runtime.mu);
      next = wall_ms() + 60000;
      continue;
    }
    json_object *input = engine_json(&e);
    json_object_object_add(input, "execution_memory", memory);
    json_object_object_add(input, "knowledge", json_object_new_string(knowledge));
    json_object *req = json_object_new_object();
    json_object_object_add(req, "model", json_object_new_string(runtime.model));
    json_object_object_add(req, "instructions", json_object_new_string(skill));
    json_object_object_add(
        req, "input",
        json_object_new_string(json_object_to_json_string_ext(input, JSON_C_TO_STRING_PLAIN)));
    json_object_object_add(req, "max_output_tokens", json_object_new_int(1500));
    json_object_object_add(req, "store", json_object_new_boolean(false));
    const char *schema = "{\"format\":{\"type\":\"json_schema\",\"name\":\"asset_policy\","
                         "\"strict\":true,\"schema\":{\"type\":\"object\",\"properties\":{"
                         "\"btc\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}},\"eth\":{"
                         "\"type\":\"array\",\"items\":{\"type\":\"number\"}},\"sol\":{\"type\":"
                         "\"array\",\"items\":{\"type\":\"number\"}},\"summary\":{\"type\":"
                         "\"string\"}},\"required\":[\"btc\",\"eth\",\"sol\",\"summary\"],"
                         "\"additionalProperties\":false}}}";
    json_object_object_add(req, "text", json_tokener_parse(schema));
    CURL *curl = curl_easy_init();
    Response *response = calloc(1, sizeof(*response));
    char auth[1024];
    snprintf(auth, sizeof(auth), "Authorization: Bearer %s", key);
    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, auth);
    headers = curl_slist_append(headers, "Content-Type: application/json");
    long status = 0;
    CURLcode result = CURLE_FAILED_INIT;
    if (curl && response) {
      curl_easy_setopt(curl, CURLOPT_URL, "https://api.openai.com/v1/responses");
      curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
      curl_easy_setopt(curl, CURLOPT_POSTFIELDS,
                       json_object_to_json_string_ext(req, JSON_C_TO_STRING_PLAIN));
      curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive);
      curl_easy_setopt(curl, CURLOPT_WRITEDATA, response);
      curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
      curl_easy_setopt(curl, CURLOPT_TIMEOUT, 45L);
      curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
      result = curl_easy_perform(curl);
      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    }
    json_object *root = response ? json_tokener_parse(response->data) : NULL;
    const char *text = root ? output_text(root) : NULL;
    json_object *policy = text ? json_tokener_parse(text) : NULL;
    double weights[MARKETS][3];
    bool valid = result == CURLE_OK && status == 200 && ai_validate(policy, weights);
    pthread_mutex_lock(&runtime.mu);
    runtime.ai_calls++;
    json_object *usage, *tokens;
    if (root && json_object_object_get_ex(root, "usage", &usage) &&
        json_object_object_get_ex(usage, "total_tokens", &tokens))
      runtime.ai_tokens += (uint64_t)json_object_get_int64(tokens);
    if (valid) {
      memcpy(runtime.proposed_weights, weights, sizeof(weights));
      runtime.proposal_ms = wall_ms();
      runtime.proposal_ready = true;
      snprintf(runtime.ai_status, sizeof(runtime.ai_status),
               "Validated proposal awaiting shadow trial; no active promotion yet");
    } else {
      runtime.ai_errors++;
      snprintf(runtime.ai_status, sizeof(runtime.ai_status),
               "Review failed (HTTP %ld, transport %d); deterministic agents "
               "continue",
               status, (int)result);
    }
    pthread_mutex_unlock(&runtime.mu);
    if (valid)
      review_save(policy, wall_ms());
    else
      fprintf(stderr, "AI review failed: HTTP %ld transport %d\n", status, (int)result);
    if (policy)
      json_object_put(policy);
    if (root)
      json_object_put(root);
    free(response);
    curl_easy_cleanup(curl);
    curl_slist_free_all(headers);
    json_object_put(req);
    json_object_put(input);
  }
  free(skill);
  free(knowledge);
  return NULL;
}
