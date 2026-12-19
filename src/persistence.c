#include "app.h"
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

void app_publish(App *a) {
    /* A slow HTTP reader must never block market-data processing. */
    if(pthread_mutex_trylock(&a->lock)==0){a->published=a->engine;pthread_mutex_unlock(&a->lock);}
}
bool persistence_enqueue(App *a) {
    if(!a->queue)return true;
    unsigned h=atomic_load_explicit(&a->queue->head,memory_order_relaxed);
    unsigned t=atomic_load_explicit(&a->queue->tail,memory_order_acquire);
    if(h-t>=QUEUE_CAP)return false;
    a->queue->slots[h%QUEUE_CAP]=a->engine;
    atomic_store_explicit(&a->queue->head,h+1,memory_order_release);
    return true;
}
static void *writer(void *arg) {
    App *a=arg;
    App *record=calloc(1,sizeof(*record));
    if(!record){atomic_store(&a->storage_failed,true);return NULL;}
    record->db=a->db;record->session=a->session;record->db_ok=true;record->running=true;
    snprintf(record->mode,sizeof(record->mode),"%s",a->mode);
    while(true) {
        unsigned t=atomic_load_explicit(&a->queue->tail,memory_order_relaxed);
        unsigned h=atomic_load_explicit(&a->queue->head,memory_order_acquire);
        if(t==h){if(atomic_load(&a->worker_stop))break;struct timespec pause={0,10000000};nanosleep(&pause,NULL);continue;}
        record->engine=a->queue->slots[t%QUEUE_CAP];
        pthread_mutex_lock(&a->db_lock);
        bool ok=db_save(record);
        pthread_mutex_unlock(&a->db_lock);
        atomic_store(&a->db_ok,ok);
        if(!ok){atomic_store(&a->storage_failed,true);break;}
        atomic_store_explicit(&a->queue->tail,t+1,memory_order_release);
    }
    a->saved_fills=record->saved_fills;a->saved_events=record->saved_events;
    free(record);return NULL;
}
bool persistence_start(App *a) {
    if(!a->db)return true;
    a->queue=calloc(1,sizeof(*a->queue));if(!a->queue)return false;
    /* Touch the full allocation before the feed starts (avoid first-use page faults). */
    volatile unsigned char *p=(volatile unsigned char *)a->queue;
    for(size_t i=0;i<sizeof(*a->queue);i+=4096)p[i]=0;
    if(pthread_create(&a->worker,NULL,writer,a)){free(a->queue);a->queue=NULL;return false;}
    return true;
}
void persistence_stop(App *a) {
    if(!a->queue)return;
    atomic_store(&a->worker_stop,true);pthread_join(a->worker,NULL);free(a->queue);a->queue=NULL;
}
