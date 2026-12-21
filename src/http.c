#include "flux.h"
#include <errno.h>
#include <libpq-fe.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
static void send_all(int fd, const char *s, size_t n) {
  while (n) {
    ssize_t w = send(fd, s, n, MSG_NOSIGNAL);
    if (w <= 0)
      return;
    s += w;
    n -= (size_t)w;
  }
}
static void respond(int fd, int code, const char *type, const char *body) {
  char h[512];
  int n = snprintf(h, sizeof(h),
                   "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: "
                   "%zu\r\nConnection: close\r\nCache-Control: "
                   "no-store\r\nX-Content-Type-Options: nosniff\r\nContent-Security-Policy: "
                   "default-src 'self'; style-src 'self'; script-src 'self'; connect-src "
                   "'self'; frame-ancestors 'none'\r\n\r\n",
                   code, code == 200 ? "OK" : "Unavailable", type, strlen(body));
  send_all(fd, h, (size_t)n);
  send_all(fd, body, strlen(body));
}
static json_object *history(const char *kind) {
  json_object *arr = json_object_new_array();
  PGconn *db = PQconnectdb(runtime.database_url);
  if (PQstatus(db) != CONNECTION_OK) {
    PQfinish(db);
    return arr;
  }
  const char *query = !strcmp(kind, "events")
                          ? "SELECT payload FROM flux_events ORDER BY id DESC LIMIT 150"
                      : !strcmp(kind, "reviews")
                          ? "SELECT payload FROM flux_reviews ORDER BY id DESC LIMIT 30"
                          : "SELECT at_ms,value FROM flux_equity ORDER BY at_ms DESC LIMIT 720";
  PGresult *r = PQexec(db, query);
  if (r && PQresultStatus(r) == PGRES_TUPLES_OK)
    for (int i = 0; i < PQntuples(r); i++) {
      json_object *o;
      if (strcmp(kind, "equity"))
        o = json_tokener_parse(PQgetvalue(r, i, 0));
      else {
        o = json_object_new_array();
        json_object_array_add(o, json_object_new_int64(strtoll(PQgetvalue(r, i, 0), NULL, 10)));
        json_object_array_add(o, json_object_new_double(strtod(PQgetvalue(r, i, 1), NULL)));
      }
      if (o)
        json_object_array_add(arr, o);
    }
  PQclear(r);
  PQfinish(db);
  return arr;
}
void *http_worker(void *arg) {
  (void)arg;
  int port = 8080;
  const char *env = getenv("PORT");
  if (env)
    port = atoi(env);
  int sock = socket(AF_INET, SOCK_STREAM, 0);
  int yes = 1;
  setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
  struct sockaddr_in addr = {.sin_family = AF_INET,
                             .sin_port = htons((uint16_t)port),
                             .sin_addr.s_addr = htonl(INADDR_ANY)};
  if (port < 1 || port > 65535 || bind(sock, (struct sockaddr *)&addr, sizeof(addr)) ||
      listen(sock, 32)) {
    perror("dashboard listen");
    close(sock);
    atomic_store(&runtime.stop, true);
    return NULL;
  }
  while (!atomic_load(&runtime.workers_stop)) {
    struct pollfd p = {.fd = sock, .events = POLLIN};
    if (poll(&p, 1, 500) <= 0)
      continue;
    int fd = accept(sock, NULL, NULL);
    if (fd < 0)
      continue;
    struct timeval tv = {.tv_sec = 2};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    char req[4096], method[12], path[256];
    ssize_t n = recv(fd, req, sizeof(req) - 1, 0);
    if (n <= 0) {
      close(fd);
      continue;
    }
    req[n] = 0;
    if (sscanf(req, "%11s %255s", method, path) != 2 || strcmp(method, "GET")) {
      respond(fd, 405, "text/plain", "Read-only dashboard");
      close(fd);
      continue;
    }
    if (!strcmp(path, "/api/state") || !strcmp(path, "/health")) {
      bool healthy = false;
      json_object *o = runtime_json(&healthy);
      int code = !strcmp(path, "/health") && !healthy ? 503 : 200;
      respond(fd, code, "application/json",
              json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN));
      json_object_put(o);
    } else if (!strcmp(path, "/api/events") || !strcmp(path, "/api/equity") ||
               !strcmp(path, "/api/reviews")) {
      json_object *o = history(path + 5);
      respond(fd, 200, "application/json",
              json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN));
      json_object_put(o);
    } else {
      const char *file = NULL, *type = "text/plain";
      if (!strcmp(path, "/")) {
        file = "dashboard/index.html";
        type = "text/html; charset=utf-8";
      } else if (!strcmp(path, "/app.js")) {
        file = "dashboard/app.js";
        type = "text/javascript";
      } else if (!strcmp(path, "/style.css")) {
        file = "dashboard/style.css";
        type = "text/css";
      }
      if (!file)
        respond(fd, 404, "text/plain", "Not found");
      else {
        FILE *f = fopen(file, "rb");
        if (!f)
          respond(fd, 404, "text/plain", "Not found");
        else {
          fseek(f, 0, SEEK_END);
          long size = ftell(f);
          rewind(f);
          char *body = size >= 0 && size < 1000000 ? malloc((size_t)size + 1) : NULL;
          if (body) {
            size_t got = fread(body, 1, (size_t)size, f);
            body[got] = 0;
            respond(fd, 200, type, body);
            free(body);
          } else
            respond(fd, 500, "text/plain", "Unavailable");
          fclose(f);
        }
      }
    }
    close(fd);
  }
  close(sock);
  return NULL;
}
