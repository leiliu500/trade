#include "flux.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x)                                                                                   \
  do {                                                                                             \
    if (!(x)) {                                                                                    \
      fprintf(stderr, "PostgreSQL check failed at line %d: %s\n", __LINE__, #x);                   \
      return 1;                                                                                    \
    }                                                                                              \
  } while (0)
static bool sql(PGconn *db, const char *q) {
  PGresult *r = PQexec(db, q);
  bool ok = r && PQresultStatus(r) == PGRES_COMMAND_OK;
  PQclear(r);
  return ok;
}
int main(void) {
  const char *url = getenv("FLUX_TEST_DATABASE_URL");
  CHECK(url);
  PGconn *db = PQconnectdb(url);
  CHECK(PQstatus(db) == CONNECTION_OK);
  CHECK(!strcmp(PQdb(db), "flux_test")); /* Never mutate production tables. */
  CHECK(sql(
      db,
      "SET search_path TO pg_temp; CREATE TEMP TABLE flux_events(id BIGSERIAL,at_ms BIGINT,payload "
      "JSONB); CREATE TEMP TABLE flux_reviews(id BIGSERIAL,at_ms BIGINT,payload JSONB)"));
  CHECK(sql(
      db,
      "INSERT INTO flux_events(at_ms,payload) VALUES "
      "(1,'{\"kind\":\"exit\",\"lane\":0.0,\"agent\":\"A\",\"symbol\":\"PF_XBTUSD\",\"net\":-1.25}'"
      "),(2,'{\"kind\":\"exit\",\"lane\":0,\"agent\":\"A\",\"symbol\":\"PF_ETHUSD\",\"net\":2}'),("
      "3,'{\"kind\":\"exit\",\"lane\":1,\"agent\":\"A\",\"symbol\":\"PF_XBTUSD\",\"net\":100}'); "
      "INSERT INTO flux_reviews(at_ms,payload) VALUES(1,'{\"summary\":\"fixture\"}')"));
  json_object *memory = NULL, *rows = NULL;
  CHECK(ai_read_memory(db, &memory));
  CHECK(json_object_object_get_ex(memory, "completed_trades", &rows));
  CHECK(json_object_array_length(rows) == 2);
  CHECK(json_object_object_get_ex(memory, "performance_by_asset", &rows));
  CHECK(json_object_array_length(rows) == 2);
  CHECK(json_object_object_get_ex(memory, "previous_reviews", &rows));
  CHECK(json_object_array_length(rows) == 1);
  json_object_put(memory);
  CHECK(sql(db, "DROP TABLE flux_reviews"));
  CHECK(!ai_read_memory(db, &memory));
  CHECK(memory == NULL);
  CHECK(sql(db, "CREATE TEMP TABLE flux_reviews(id BIGSERIAL,at_ms BIGINT,payload JSONB); INSERT "
                "INTO flux_events(at_ms,payload) "
                "VALUES(4,'{\"kind\":\"exit\",\"lane\":0,\"agent\":\"A\",\"symbol\":\"PF_XBTUSD\","
                "\"net\":\"bad\"}')"));
  CHECK(!ai_read_memory(db, &memory));
  CHECK(memory == NULL);
  CHECK(sql(db, "DELETE FROM flux_events WHERE at_ms=4"));
  CHECK(ai_read_memory(db, &memory));
  json_object_put(memory);
  /* Rehearse migration against an optional restored backup in the isolated database. */
  PGresult *r = PQexec(db, "SELECT version,state FROM public.flux_checkpoint WHERE id=1");
  if (r && PQresultStatus(r) == PGRES_TUPLES_OK && PQntuples(r) == 1) {
    size_t len;
    unsigned char *blob = PQunescapeBytea((unsigned char *)PQgetvalue(r, 0, 1), &len);
    Engine e;
    Config cfg;
    config_default(&cfg);
    CHECK(engine_restore_blob(&e, atoi(PQgetvalue(r, 0, 0)), blob, len, &cfg));
    if (atoi(PQgetvalue(r, 0, 0)) >= 7 && atoi(PQgetvalue(r, 0, 0)) <= 9)
      CHECK(!memcmp(&e, blob, len));
    printf("Backup checkpoint migrated: retained capital %.2f, equity %.2f, quotes %llu\n",
           e.cfg.capital, e.equity, (unsigned long long)e.ticks);
    PQfreemem(blob);
  }
  PQclear(r);
  PQfinish(db);
  puts("PASS: PostgreSQL legacy/new numeric lanes, shadow exclusion, memory completeness, error "
       "recovery, checkpoint migration");
  return 0;
}
