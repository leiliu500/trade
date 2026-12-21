#include "flux.h"
#include <libpq-fe.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static PGconn *writer;
static bool sql(PGconn *db, const char *s) {
  PGresult *r = PQexec(db, s);
  bool ok = r && (PQresultStatus(r) == PGRES_COMMAND_OK || PQresultStatus(r) == PGRES_TUPLES_OK);
  if (!ok)
    fprintf(stderr, "PostgreSQL operation failed\n");
  PQclear(r);
  return ok;
}
bool storage_restore(Engine *e) {
  writer = PQconnectdb(runtime.database_url);
  if (PQstatus(writer) != CONNECTION_OK) {
    fprintf(stderr, "Cannot connect to PostgreSQL; no fresh-account fallback\n");
    return false;
  }
  PGresult *r = PQexec(writer, "SELECT pg_try_advisory_lock(761235012)");
  bool locked = r && PQresultStatus(r) == PGRES_TUPLES_OK && PQntuples(r) == 1 &&
                !strcmp(PQgetvalue(r, 0, 0), "t");
  PQclear(r);
  if (!locked) {
    fprintf(stderr, "Another engine owns this PostgreSQL account\n");
    return false;
  }
  if (!sql(writer, "CREATE TABLE IF NOT EXISTS flux_events(id BIGSERIAL PRIMARY "
                   "KEY,at_ms BIGINT NOT NULL,payload JSONB NOT NULL);CREATE TABLE IF "
                   "NOT EXISTS flux_checkpoint(id INT PRIMARY KEY,version INT NOT "
                   "NULL,state BYTEA NOT NULL,summary JSONB NOT NULL);CREATE TABLE IF "
                   "NOT EXISTS flux_equity(at_ms BIGINT PRIMARY KEY,value DOUBLE "
                   "PRECISION NOT NULL);CREATE TABLE IF NOT EXISTS flux_reviews(id "
                   "BIGSERIAL PRIMARY KEY,at_ms BIGINT NOT NULL,payload JSONB NOT "
                   "NULL);CREATE INDEX IF NOT EXISTS flux_events_at ON "
                   "flux_events(at_ms);CREATE TABLE IF NOT EXISTS "
                   "flux_market_events(id BIGSERIAL PRIMARY KEY,recv_ms BIGINT NOT "
                   "NULL,payload JSONB NOT NULL);CREATE INDEX IF NOT EXISTS "
                   "flux_market_time ON flux_market_events(recv_ms);"))
    return false;
  r = PQexec(writer, "SELECT version,state FROM flux_checkpoint WHERE id=1");
  if (!r || PQresultStatus(r) != PGRES_TUPLES_OK) {
    PQclear(r);
    return false;
  }
  bool ok = true;
  if (PQntuples(r)) {
    size_t size = 0;
    unsigned char *bytes = PQunescapeBytea((const unsigned char *)PQgetvalue(r, 0, 1), &size);
    int version = atoi(PQgetvalue(r, 0, 0));
    Config cfg = e->cfg;
    if (!engine_restore_blob(e, version, bytes, size, &cfg)) {
      fprintf(stderr,
              "Checkpoint version/size or account configuration incompatible; refusing reset\n");
      ok = false;
    } else {
      engine_disconnect(e);
      e->now_ms = wall_ms();
      if (version == 7) {
        /* Preserve portfolio and legacy open positions; start new trials at migration. */
        research_init(e);
        fprintf(stderr, "Migrated checkpoint v7; account history and open positions retained\n");
      }
      if (version < 9) {
        e->policy.started_ms = e->now_ms;
        fprintf(stderr, "Migrated policies to v9; portfolio and exploration losses retained\n");
      }
      if (version < STATE_VERSION) {
        budget_init(e);
        fprintf(stderr,"Migrated to v10 per-asset allowances; lifetime losses and portfolio stop retained\n");
      }
    }
    PQfreemem(bytes);
  }
  PQclear(r);
  return ok;
}
void *storage_worker(void *arg) {
  (void)arg;
  PGconn *db = writer;
  uint64_t last_equity = 0;
  if (!db || PQstatus(db) != CONNECTION_OK)
    goto fail;
  while (true) {
    Engine e;
    bool ready;
    pthread_mutex_lock(&runtime.mu);
    e = runtime.snapshot;
    ready = runtime.ready;
    unsigned event_limit = runtime.snapshot_event_head;
    pthread_mutex_unlock(&runtime.mu);
    if (!sql(db, "BEGIN"))
      goto fail;
    Event v;
    while (atomic_load_explicit(&runtime.events.tail, memory_order_relaxed) != event_limit &&
           event_pop(&v)) {
      json_object *o = event_json(&v);
      char ts[32];
      snprintf(ts, sizeof(ts), "%llu", (unsigned long long)v.at_ms);
      const char *values[] = {ts, json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN)};
      PGresult *r =
          PQexecParams(db, "INSERT INTO flux_events(at_ms,payload) VALUES($1::bigint,$2::jsonb)", 2,
                       NULL, values, NULL, NULL, 0);
      bool ok = r && PQresultStatus(r) == PGRES_COMMAND_OK;
      PQclear(r);
      json_object_put(o);
      if (!ok)
        goto fail;
    }
    char packet[16384];
    uint64_t received;
    unsigned batch = 0;
    while (batch++ < 512 && record_pop(packet, sizeof(packet), &received)) {
      char ts[32];
      snprintf(ts, sizeof(ts), "%llu", (unsigned long long)received);
      const char *values[] = {ts, packet};
      PGresult *r = PQexecParams(db,
                                 "INSERT INTO flux_market_events(recv_ms,payload) "
                                 "VALUES($1::bigint,$2::jsonb)",
                                 2, NULL, values, NULL, NULL, 0);
      bool ok = r && PQresultStatus(r) == PGRES_COMMAND_OK;
      PQclear(r);
      if (!ok)
        goto fail;
    }
    if (ready) {
      json_object *summary = engine_json(&e);
      char version[16];
      snprintf(version, sizeof(version), "%d", STATE_VERSION);
      const char *values[] = {version, (const char *)&e,
                              json_object_to_json_string_ext(summary, JSON_C_TO_STRING_PLAIN)};
      int lengths[] = {0, sizeof(e), 0}, formats[] = {0, 1, 0};
      Oid types[] = {23, 17, 3802};
      PGresult *r = PQexecParams(db,
                                 "INSERT INTO flux_checkpoint VALUES(1,$1,$2,$3) ON "
                                 "CONFLICT(id) DO UPDATE SET "
                                 "version=EXCLUDED.version,state=EXCLUDED.state,summary="
                                 "EXCLUDED.summary",
                                 3, types, values, lengths, formats, 0);
      bool ok = r && PQresultStatus(r) == PGRES_COMMAND_OK;
      PQclear(r);
      json_object_put(summary);
      if (!ok)
        goto fail;
      if (e.now_ms - last_equity >= 10000) {
        char ts[32], eq[64];
        snprintf(ts, sizeof(ts), "%llu", (unsigned long long)e.now_ms);
        snprintf(eq, sizeof(eq), "%.12g", e.equity);
        const char *v[] = {ts, eq};
        r = PQexecParams(db,
                         "INSERT INTO flux_equity VALUES($1::bigint,$2::double "
                         "precision) ON CONFLICT DO NOTHING",
                         2, NULL, v, NULL, NULL, 0);
        ok = r && PQresultStatus(r) == PGRES_COMMAND_OK;
        PQclear(r);
        if (!ok)
          goto fail;
        last_equity = e.now_ms;
      }
    }
    if (!sql(db, "COMMIT"))
      goto fail;
    if (atomic_load(&runtime.workers_stop))
      break;
    usleep(500000);
  }
  PQfinish(db);
  writer = NULL;
  return NULL;
fail:
  atomic_store(&runtime.storage_failed, 1);
  fprintf(stderr, "PostgreSQL persistence failed; engine entries disabled. "
                  "Restart required.\n");
  if (db)
    PQfinish(db);
  writer = NULL;
  return NULL;
}
