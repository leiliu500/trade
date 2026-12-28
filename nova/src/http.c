#include "nova.h"
#include "../lottery/lottery.h"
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
                   code, code == 200 ? "OK" : code == 400 ? "Bad Request" : "Unavailable", type, strlen(body));
  send_all(fd, h, (size_t)n);
  send_all(fd, body, strlen(body));
}
static json_object *current(bool *healthy) {
  NEngine *e=malloc(sizeof(*e));
  if(!e){*healthy=false;return json_object_new_object();}
  pthread_mutex_lock(&nr.mu);
  *e=nr.snapshot;
  json_object *o=n_json(e);
  json_object_object_add(o,"ai_status",json_object_new_string(nr.ai_status));
  json_object_object_add(o,"ai_retry_ms",json_object_new_int64((int64_t)nr.ai_retry_ms));
  json_object_object_add(o,"ai_calls",json_object_new_int64((int64_t)nr.ai_calls));
  json_object_object_add(o,"ai_errors",json_object_new_int64((int64_t)nr.ai_errors));
  json_object_object_add(o,"ai_tokens",json_object_new_int64((int64_t)nr.ai_tokens));
  json_object_object_add(o,"catalog_status",json_object_new_string(nr.catalog.status));
  pthread_mutex_unlock(&nr.mu);
  uint64_t now=n_wall();
  *healthy=e->stream_up[0]&&!atomic_load(&nr.storage_failed)&&now>=e->now_ms&&now-e->now_ms<3000;
  for(int g=0;g<3;g++)if(!e->assets[g].valid||now<e->assets[g].recv_ms||now-e->assets[g].recv_ms>5000)*healthy=false;
  bool calendar_fresh=n_calendar_fresh(e,now);
  bool options_open=n_options_open(e,now);
  bool options_ready=e->stream_up[1]&&e->stream_up[2]&&calendar_fresh;
  if(options_open)for(int g=3;g<5;g++) {
    bool call=false,put=false;
    if(!e->assets[g].valid||now<e->assets[g].recv_ms||now-e->assets[g].recv_ms>5000)options_ready=false;
    for(int i=5;i<N_ASSETS;i++) {
      NAsset *a=&e->assets[i];
      if(a->group==g&&a->eligible&&a->valid&&now>=a->recv_ms&&now-a->recv_ms<=5000) {
        if(a->direction>0)call=true;else put=true;
      }
    }
    if(!call||!put)options_ready=false;
  }
  if(options_open&&!options_ready)*healthy=false;
  json_object_object_add(o,"calendar_fresh",json_object_new_boolean(calendar_fresh));
  json_object_object_add(o,"options_session_open",json_object_new_boolean(options_open));
  json_object_object_add(o,"options_ready",json_object_new_boolean(options_ready));
  json_object_object_add(o,"credentials_configured",json_object_new_boolean(nr.credentials));
  json_object_object_add(o,"ai_enabled",json_object_new_boolean(nr.ai_enabled));
  json_object_object_add(o,"healthy",json_object_new_boolean(*healthy));
  json_object_object_add(o,"served_ms",json_object_new_int64((int64_t)now));
  free(e);return o;
}
void *n_http_worker(void *arg) {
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
    atomic_store(&nr.stop, true);
    return NULL;
  }
  while (!atomic_load(&nr.workers_stop)) {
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
      json_object *o = current(&healthy);
      int code = !strcmp(path, "/health") && !healthy ? 503 : 200;
      respond(fd, code, "application/json",
              json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN));
      json_object_put(o);
    } else if (!strcmp(path, "/api/lottery") || !strcmp(path, "/api/lottery/example") ||
               !strncmp(path, "/api/lottery/model?", sizeof("/api/lottery/model?") - 1)) {
      json_object *o = !strcmp(path, "/api/lottery") ? l_dashboard()
                       : !strcmp(path, "/api/lottery/example") ? l_report(L_EXAMPLE_TIME, NULL)
                       : l_scenario(path);
      respond(fd, o ? 200 : 400, "application/json",
              o ? json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN)
                : "{\"error\":\"Invalid game, jackpot or sales\"}");
      json_object_put(o);
    } else {
      const char *file = NULL, *type = "text/plain";
      if (!strcmp(path, "/")) {
        file = "nova/dashboard/index.html";
        type = "text/html; charset=utf-8";
      } else if (!strcmp(path, "/app.js")) {
        file = "nova/dashboard/app.js";
        type = "text/javascript";
      } else if (!strcmp(path, "/research.js")) {
        file = "nova/dashboard/research.js";
        type = "text/javascript";
      } else if (!strcmp(path, "/api/research")) {
        file = "research-status/report.json";
        type = "application/json";
      } else if (!strcmp(path, "/lottery.js")) {
        file = "nova/dashboard/lottery.js";
        type = "text/javascript";
      } else if (!strcmp(path, "/style.css")) {
        file = "nova/dashboard/style.css";
        type = "text/css";
      }
      if (!file)
        respond(fd, 404, "text/plain", "Not found");
      else {
        FILE *f = fopen(file, "rb");
        if (!f && !strcmp(path, "/api/research"))
          respond(fd, 503, type, "{\"error\":\"Research snapshot unavailable\"}");
        else if (!f)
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
  l_shutdown();
  return NULL;
}
