#include "nova.h"
#include <libpq-fe.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static PGconn *db;
static uint64_t saved_seq;
static bool command(const char *sql) {
  PGresult *r=PQexec(db,sql);bool ok=r&&PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);return ok;
}
static bool same_config(const NConfig *a,const NConfig *b) {
  return a->capital==b->capital&&a->crypto_size==b->crypto_size&&a->option_size==b->option_size&&
    a->crypto_fee_bps==b->crypto_fee_bps&&a->option_fee==b->option_fee&&a->slippage_bps==b->slippage_bps&&
    a->drawdown_pct==b->drawdown_pct&&a->funding_bps_hour==b->funding_bps_hour&&a->warmup_ms==b->warmup_ms&&a->cooldown_ms==b->cooldown_ms&&a->fill_delay_ms==b->fill_delay_ms;
}
bool n_restore(NEngine *e) {
  const char *url=getenv("FLUX_DATABASE_URL");if(!url||!*url)return false;
  db=PQconnectdb(url);if(PQstatus(db)!=CONNECTION_OK)return false;
  if(!command("SET statement_timeout='5s'"))return false;
  PGresult *r=PQexec(db,"SELECT pg_try_advisory_lock(734829105)");
  bool locked=r&&PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r)==1&&!strcmp(PQgetvalue(r,0,0),"t");
  PQclear(r);if(!locked)return false;
  if(!command("CREATE TABLE IF NOT EXISTS nova_perp_checkpoint (id integer PRIMARY KEY CHECK(id=1), version integer NOT NULL, state bytea NOT NULL);"
              "CREATE TABLE IF NOT EXISTS nova_perp_events (seq bigint PRIMARY KEY, at_ms bigint NOT NULL, payload jsonb NOT NULL);"
              "CREATE TABLE IF NOT EXISTS nova_perp_equity (at_ms bigint PRIMARY KEY, value double precision NOT NULL)"))return false;
  r=PQexecParams(db,"SELECT state FROM nova_perp_checkpoint WHERE id=1 AND version=2",0,NULL,NULL,NULL,NULL,1);
  if(!r||PQresultStatus(r)!=PGRES_TUPLES_OK){PQclear(r);return false;}
  if(PQntuples(r)) {
    NEngine *old=malloc(sizeof(*old));if(!old){PQclear(r);return false;}
    if(PQgetlength(r,0,0)!=(int)sizeof(*old)){free(old);PQclear(r);return false;}
    memcpy(old,PQgetvalue(r,0,0),sizeof(*old));
    bool ok=old->version==N_VERSION&&same_config(&old->cfg,&e->cfg);
    if(ok){*e=*old;saved_seq=e->event_seq;e->now_ms=n_wall();n_revalidate(e);}
    free(old);PQclear(r);return ok;
  }
  PQclear(r);
  r=PQexec(db,"SELECT count(*) FROM nova_perp_checkpoint");
  bool empty=r&&PQresultStatus(r)==PGRES_TUPLES_OK&&!strcmp(PQgetvalue(r,0,0),"0");PQclear(r);
  return empty;
}
static bool persist(const NEngine *e) {
  if(e->event_seq<saved_seq||e->event_seq-saved_seq>N_EVENTS)return false;
  if(!command("BEGIN"))return false;
  bool ok=true;
  for(uint64_t s=saved_seq+1;s<=e->event_seq&&ok;s++) {
    const NEvent *v=&e->events[(s-1)%N_EVENTS];json_object *o=n_event_json(v);
    char seq[32],at[32];snprintf(seq,sizeof(seq),"%llu",(unsigned long long)v->seq);snprintf(at,sizeof(at),"%llu",(unsigned long long)v->at_ms);
    const char *values[]={seq,at,json_object_to_json_string_ext(o,JSON_C_TO_STRING_PLAIN)};
    PGresult *r=PQexecParams(db,"INSERT INTO nova_perp_events(seq,at_ms,payload) VALUES($1,$2,$3::jsonb)",3,NULL,values,NULL,NULL,0);
    ok=r&&PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);json_object_put(o);
  }
  if(ok) {
    const char *values[]={(const char *)e};int lengths[]={(int)sizeof(*e)},formats[]={1};Oid types[]={17};
    PGresult *r=PQexecParams(db,"INSERT INTO nova_perp_checkpoint(id,version,state) VALUES(1,2,$1) ON CONFLICT(id) DO UPDATE SET version=2,state=EXCLUDED.state",1,types,values,lengths,formats,0);
    ok=r&&PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);
  }
  if(ok) {
    char at[32],value[64];snprintf(at,sizeof(at),"%llu",(unsigned long long)(e->now_ms/10000*10000));snprintf(value,sizeof(value),"%.10f",e->equity);
    const char *values[]={at,value};PGresult *r=PQexecParams(db,"INSERT INTO nova_perp_equity VALUES($1,$2) ON CONFLICT(at_ms) DO UPDATE SET value=EXCLUDED.value",2,NULL,values,NULL,NULL,0);
    ok=r&&PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);
  }
  if(ok)ok=command("COMMIT");else command("ROLLBACK");
  if(ok)saved_seq=e->event_seq;
  return ok;
}
void *n_storage_worker(void *arg) {
  (void)arg;NEngine *e=malloc(sizeof(*e));if(!e){atomic_store(&nr.storage_failed,true);return NULL;}
  do {
    pthread_mutex_lock(&nr.mu);*e=nr.snapshot;pthread_mutex_unlock(&nr.mu);
    if(!persist(e)){atomic_store(&nr.storage_failed,true);break;}
    if(atomic_load(&nr.workers_stop))break;
    usleep(250000);
  }while(true);
  free(e);return NULL;
}
void n_storage_finish(void){if(db){PQfinish(db);db=NULL;}}
