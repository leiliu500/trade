#include "flux.h"
#include <libpq-fe.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PACKETS 1024
static struct {
  char bytes[PACKETS][16384];
  uint64_t recv[PACKETS];
  atomic_uint head, tail;
  atomic_ulong drops;
} capture;
void record_enqueue(const char *data, size_t len, uint64_t recv) {
  unsigned h = atomic_load_explicit(&capture.head, memory_order_relaxed), next = (h + 1) % PACKETS;
  if (len >= sizeof(capture.bytes[0]) ||
      next == atomic_load_explicit(&capture.tail, memory_order_acquire)) {
    atomic_fetch_add(&capture.drops, 1);
    return;
  }
  memcpy(capture.bytes[h], data, len);
  capture.bytes[h][len] = 0;
  capture.recv[h] = recv;
  atomic_store_explicit(&capture.head, next, memory_order_release);
}
bool record_pop(char *data, size_t cap, uint64_t *recv) {
  unsigned t = atomic_load_explicit(&capture.tail, memory_order_relaxed);
  if (t == atomic_load_explicit(&capture.head, memory_order_acquire))
    return false;
  snprintf(data, cap, "%s", capture.bytes[t]);
  *recv = capture.recv[t];
  atomic_store_explicit(&capture.tail, (t + 1) % PACKETS, memory_order_release);
  return true;
}
uint64_t record_dropped(void) { return atomic_load(&capture.drops); }
int record_export(const char *path) {
  PGconn *db = PQconnectdb(runtime.database_url);
  if (PQstatus(db) != CONNECTION_OK) {
    PQfinish(db);
    return 1;
  }
  FILE *f = fopen(path, "wx");
  if (!f) {
    perror(path);
    PQfinish(db);
    return 1;
  }
  PGresult *r = PQexec(db, "BEGIN READ ONLY;DECLARE capture_cursor CURSOR FOR SELECT "
                           "recv_ms,payload FROM flux_market_events ORDER BY id");
  bool ok = r && PQresultStatus(r) == PGRES_COMMAND_OK;
  PQclear(r);
  unsigned long count = 0;
  while (ok) {
    r = PQexec(db, "FETCH 1000 FROM capture_cursor");
    if (!r || PQresultStatus(r) != PGRES_TUPLES_OK) {
      ok = false;
      PQclear(r);
      break;
    }
    int rows = PQntuples(r);
    for (int i = 0; i < rows; i++) {
      if (fprintf(f, "{\"recv_ms\":%s,\"payload\":%s}\n", PQgetvalue(r, i, 0),
                  PQgetvalue(r, i, 1)) < 0)
        ok = false;
      count++;
    }
    PQclear(r);
    if (!rows)
      break;
  }
  if (fclose(f))
    ok = false;
  PQfinish(db);
  fprintf(stderr, "Exported %lu packets; status=%s\n", count, ok ? "complete" : "incomplete");
  return ok ? 0 : 1;
}
