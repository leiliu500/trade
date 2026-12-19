#ifndef APP_H
#define APP_H
#include "engine.h"
#include <json-c/json.h>
#include <libpq-fe.h>
#include <pthread.h>
#include <libwebsockets.h>
#include <microhttpd.h>
#include <stdatomic.h>
#define QUEUE_CAP 64
typedef struct {
    Engine slots[QUEUE_CAP];
    _Atomic unsigned head, tail;
} PersistQueue;
typedef struct {
    Engine engine;
    Engine published;
    pthread_mutex_t lock;
    pthread_mutex_t db_lock;
    PGconn *db;
    int64_t session;
    uint64_t saved_fills, saved_events;
    char mode[16];
    _Atomic bool db_ok, running, worker_stop, storage_failed;
    PersistQueue *queue;
    pthread_t worker;
    struct MHD_Daemon *http;
} App;
int64_t wall_ms(void);
uint64_t mono_ns(void);
void app_publish(App *a);
bool persistence_start(App *a);
bool persistence_enqueue(App *a);
void persistence_stop(App *a);
json_object *app_snapshot(const App *a, bool history);
bool db_open(App *a,const char *url);
bool db_save(App *a);
void db_close(App *a,const char *status);
json_object *db_sessions(App *a);
json_object *db_session(App *a,const char *id);
bool http_start(App *a,unsigned short port);
void http_stop(App *a);
struct lws_context *feed_start(App *a);
void feed_poll(struct lws_context *ctx,App *a);
bool feed_message(App *a,const char *data,size_t len);
void demo_tick(Engine *e,int64_t now,int step);
int replay_run(App *a,const char *path);
#endif
