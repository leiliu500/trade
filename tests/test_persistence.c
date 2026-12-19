#include "app.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
static _Atomic unsigned writes;
static _Atomic bool fail;
bool db_save(App *a) {
    if(atomic_load(&fail))return false;
    unsigned n=atomic_fetch_add(&writes,1);
    assert(a->engine.now==(int64_t)n+1);
    assert(a->engine.cash==10000+(double)n);
    a->saved_events=a->engine.event_seq;
    struct timespec pause={0,100000};nanosleep(&pause,NULL);return true;
}
int main(void) {
    App *a=calloc(1,sizeof(*a));assert(a);a->queue=calloc(1,sizeof(*a->queue));assert(a->queue);
    for(int i=0;i<QUEUE_CAP;i++){a->engine.now=i;assert(persistence_enqueue(a));}
    assert(!persistence_enqueue(a));assert(atomic_load(&a->queue->head)==QUEUE_CAP);
    for(int i=0;i<QUEUE_CAP;i++)assert(a->queue->slots[i].now==i);
    free(a->queue);a->queue=NULL;
    pthread_mutex_init(&a->lock,NULL);pthread_mutex_init(&a->db_lock,NULL);
    a->db=(PGconn *)a;assert(persistence_start(a));
    for(int i=0;i<1000;i++) {
        a->engine.now=i+1;a->engine.cash=10000+i;a->engine.event_seq=i+1;
        while(!persistence_enqueue(a)){struct timespec p={0,100000};nanosleep(&p,NULL);}
        /* Verify subsequent producer mutation never changes already queued snapshots. */
        a->engine.cash=-1;
    }
    persistence_stop(a);assert(atomic_load(&writes)==1000&&a->saved_events==1000);
    atomic_store(&a->worker_stop,false);atomic_store(&fail,true);
    assert(persistence_start(a));assert(persistence_enqueue(a));persistence_stop(a);
    assert(atomic_load(&a->storage_failed));
    pthread_mutex_destroy(&a->lock);pthread_mutex_destroy(&a->db_lock);free(a);
    puts("PASS: queue capacity, FIFO ownership, concurrent snapshot isolation, drain, database failure flag");
}
