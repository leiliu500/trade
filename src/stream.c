#include "flux.h"
#include <libwebsockets.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
typedef struct {
  Engine *e;
  int sub;
  bool up, unified, connecting;
  size_t used;
  char frame[1024 * 1024];
  uint64_t last_rx, last_ping;
} Feed;
static Feed feed;
static lws_sorted_usec_list_t service_timer;
static struct lws_context *service_context;
static void timer_wake(lws_sorted_usec_list_t *timer) {
  lws_sul_schedule(service_context, 0, timer, timer_wake, 250 * LWS_US_PER_MS);
}
static int callback(struct lws *wsi, enum lws_callback_reasons reason, void *user, void *in,
                    size_t len) {
  (void)user;
  switch (reason) {
  case LWS_CALLBACK_CLIENT_ESTABLISHED:
    feed.up = true;
    feed.connecting = false;
    feed.sub = 0;
    feed.used = 0;
    feed.e->connected = true;
    feed.last_rx = wall_ms();
    snprintf(feed.e->status, sizeof(feed.e->status), "Connected to Kraken %s; paper execution",
             feed.unified ? "Unified" : "Futures");
    lws_callback_on_writable(wsi);
    break;
  case LWS_CALLBACK_CLIENT_WRITEABLE: {
    unsigned char msg[LWS_PRE + 1024];
    char *out = (char *)msg + LWS_PRE;
    int n;
    if (feed.sub < 2) {
      const char *ch = feed.sub == 0 ? "ticker" : "trade";
      if (feed.unified)
        n = snprintf(out, 1024,
                     "{\"method\":\"subscribe\",\"params\":{\"channel\":\"%s\",\"asset_"
                     "class\":\"derivatives\",\"symbol\":[\"PF_XBTUSD\",\"PF_ETHUSD\","
                     "\"PF_SOLUSD\"],\"snapshot\":true},\"req_id\":%d}",
                     ch, feed.sub + 1);
      else
        n = snprintf(out, 1024,
                     "{\"event\":\"subscribe\",\"feed\":\"%s\",\"product_ids\":"
                     "[\"PF_XBTUSD\",\"PF_ETHUSD\",\"PF_SOLUSD\"]}",
                     ch);
      feed.sub++;
    } else
      n = snprintf(out, 1024, "%s",
                   feed.unified ? "{\"method\":\"ping\"}" : "{\"event\":\"ping\"}");
    if (lws_write(wsi, msg + LWS_PRE, (size_t)n, LWS_WRITE_TEXT) != n)
      return -1;
    feed.last_ping = wall_ms();
    if (feed.sub < 2)
      lws_callback_on_writable(wsi);
    break;
  }
  case LWS_CALLBACK_CLIENT_RECEIVE:
    if (feed.used + len >= sizeof(feed.frame))
      return -1;
    memcpy(feed.frame + feed.used, in, len);
    feed.used += len;
    feed.last_rx = wall_ms();
    if (lws_is_final_fragment(wsi) && !lws_remaining_packet_payload(wsi)) {
      if (feed_parse(feed.e, feed.frame, feed.used, feed.last_rx) == -2)
        return -1;
      feed.used = 0;
    }
    break;
  case LWS_CALLBACK_CLIENT_CONNECTION_ERROR:
  case LWS_CALLBACK_CLIENT_CLOSED:
    feed.up = false;
    feed.connecting = false;
    engine_disconnect(feed.e);
    break;
  default:
    break;
  }
  return 0;
}
int stream_run(Engine *e, unsigned seconds) {
  const char *protocol = getenv("KRAKEN_PROTOCOL");
  feed = (Feed){.e = e, .unified = !protocol || strcmp(protocol, "legacy")};
  struct lws_protocols protocols[] = {{"flux", callback, 0, 65536, 0, NULL, 0},
                                      {NULL, NULL, 0, 0, 0, NULL, 0}};
  struct lws_context_creation_info ci = {0};
  ci.port = CONTEXT_PORT_NO_LISTEN;
  ci.protocols = protocols;
  ci.options = LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT;
  lws_set_log_level(LLL_ERR | LLL_WARN, NULL);
  struct lws_context *ctx = lws_create_context(&ci);
  if (!ctx)
    return 1;
  service_context = ctx;
  lws_sul_schedule(ctx, 0, &service_timer, timer_wake, 250 * LWS_US_PER_MS);
  uint64_t started = wall_ms(), next = 0, last_publish = 0;
  unsigned backoff = 1;
  struct lws *wsi = NULL;
  while (!atomic_load(&runtime.stop) &&
         (!seconds || wall_ms() - started < (uint64_t)seconds * 1000)) {
    uint64_t now = wall_ms();
    if (!feed.up && !feed.connecting && now >= next) {
      const char *host = feed.unified ? "uws.kraken.com" : "futures.kraken.com";
      struct lws_client_connect_info cc = {0};
      cc.context = ctx;
      cc.address = host;
      cc.port = 443;
      cc.path = feed.unified ? "/v2/public" : "/ws/v1";
      cc.host = host;
      cc.origin = host;
      cc.protocol = "flux";
      cc.ssl_connection = LCCSCF_USE_SSL;
      feed.connecting = true;
      wsi = lws_client_connect_via_info(&cc);
      if (!wsi)
        feed.connecting = false;
      next = now + backoff * 1000;
      backoff = backoff < 30 ? backoff * 2 : 30;
    }
    lws_service(ctx, 50);
    now = wall_ms();
    if (feed.up) {
      backoff = 1;
      next = now + 1000;
      if (now - feed.last_rx > 30000) {
        lws_set_timeout(wsi, PENDING_TIMEOUT_CLOSE_SEND, LWS_TO_KILL_ASYNC);
      } else if (now - feed.last_ping > 15000)
        lws_callback_on_writable(wsi);
    }
    if (now - last_publish >= 500) {
      engine_maintenance(e, now);
      runtime_publish(e);
      last_publish = now;
    }
  }
  lws_sul_cancel(&service_timer);
  lws_context_destroy(ctx);
  engine_disconnect(e);
  runtime_publish(e);
  return 0;
}
