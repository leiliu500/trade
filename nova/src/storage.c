#include "nova.h"
#include <libpq-fe.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static PGconn *db;
static uint64_t saved_seq,saved_capture;
static bool command(const char *sql) {
  PGresult *r=PQexec(db,sql);bool ok=r&&PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);return ok;
}
static bool same_config(const NConfig *a,const NConfig *b) {
  return a->capital==b->capital&&a->crypto_size==b->crypto_size&&a->option_size==b->option_size&&
    a->crypto_fee_bps==b->crypto_fee_bps&&a->option_fee==b->option_fee&&a->slippage_bps==b->slippage_bps&&
    a->drawdown_pct==b->drawdown_pct&&a->funding_bps_hour==b->funding_bps_hour&&a->warmup_ms==b->warmup_ms&&a->cooldown_ms==b->cooldown_ms&&a->fill_delay_ms==b->fill_delay_ms;
}
static bool restore_rule_totals(NEngine *e) {
  /* The exclusive account lock and checkpoint watermark bound this replay.
     Bounded pages avoid loading the full execution history into a PGresult. */
  e->rule_totals=(NRuleTotals){.ready=true};
  e->spy_rule_totals=(NRuleTotals){.ready=true};
  uint64_t after=0;char watermark[32];snprintf(watermark,sizeof(watermark),"%llu",(unsigned long long)e->event_seq);
  for(;;) {
    char cursor[32];snprintf(cursor,sizeof(cursor),"%llu",(unsigned long long)after);
    const char *params[]={cursor,watermark};
    PGresult *r=PQexecParams(db,"SELECT seq,payload FROM nova_perp_events WHERE seq>$1::bigint AND seq<=$2::bigint "
      "AND (payload->>'group')::numeric IN (3,4) AND payload->>'kind' IN ('entry','exit') ORDER BY seq LIMIT 1000",
      2,NULL,params,NULL,NULL,0);
    if(!r||PQresultStatus(r)!=PGRES_TUPLES_OK){PQclear(r);return false;}
    int count=PQntuples(r);bool ok=true;
    for(int i=0;i<count&&ok;i++) {
      json_object *o=json_tokener_parse(PQgetvalue(r,i,1));NEvent v={0};
      if(!json_object_is_type(o,json_type_object)){json_object_put(o);ok=false;break;}
      v.seq=strtoull(PQgetvalue(r,i,0),NULL,10);v.at_ms=(uint64_t)n_number(o,"at_ms");
      v.group=(int)n_number(o,"group");v.agent=(int)n_number(o,"agent");v.side=(int)n_number(o,"side");
      v.price=n_number(o,"price");v.qty=n_number(o,"qty");v.net=n_number(o,"net");v.fee=n_number(o,"fee");v.funding=n_number(o,"funding");
      snprintf(v.symbol,sizeof(v.symbol),"%s",n_string(o,"symbol"));
      snprintf(v.kind,sizeof(v.kind),"%s",n_string(o,"kind"));snprintf(v.reason,sizeof(v.reason),"%s",n_string(o,"reason"));
      json_object *meta=n_member(o,"decision");uint64_t entry_seq=(uint64_t)n_number(meta,"entry_seq");
      NRuleTotals *totals=v.group==3?&e->spy_rule_totals:&e->rule_totals;
      /* Pre-v3 records lack entry_seq. Match the one open entry per root. */
      if(!entry_seq&&n_number(meta,"strategy_version")<3)entry_seq=totals->entry.seq;
      ok=(v.group==3||v.group==4)&&v.seq==(uint64_t)n_number(o,"seq")&&v.seq>after&&*v.symbol&&
        n_rule_record(totals,&v,entry_seq);
      after=v.seq;json_object_put(o);
    }
    PQclear(r);if(!ok)return false;if(count<1000)break;
  }
  for(int g=3;g<=4;g++) {
    const NRuleTotals *totals=g==3?&e->spy_rule_totals:&e->rule_totals;
    NTradeMeta *m=&e->ext.trades[g];
    if(totals->open&&!m->entry_seq&&m->strategy_version<3)m->entry_seq=totals->entry.seq;
    if(totals->open&&m->entry_seq!=totals->entry.seq)return false;
  }
  return n_rule_totals_valid(e);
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
              "CREATE TABLE IF NOT EXISTS nova_perp_equity (at_ms bigint PRIMARY KEY, value double precision NOT NULL);"
              "CREATE TABLE IF NOT EXISTS nova_market_samples (seq bigint PRIMARY KEY, at_ms bigint NOT NULL, payload jsonb NOT NULL)"))return false;
  r=PQexecParams(db,"SELECT state FROM nova_perp_checkpoint WHERE id=1",0,NULL,NULL,NULL,NULL,1);
  if(!r||PQresultStatus(r)!=PGRES_TUPLES_OK){PQclear(r);return false;}
  if(PQntuples(r)) {
    NEngine *old=malloc(sizeof(*old));if(!old){PQclear(r);return false;}
    bool ok=n_upgrade(old,PQgetvalue(r,0,0),(size_t)PQgetlength(r,0,0))&&same_config(&old->cfg,&e->cfg)&&restore_rule_totals(old);
    if(ok){*e=*old;saved_seq=e->event_seq;saved_capture=e->ext.capture_seq;e->now_ms=n_wall();n_revalidate(e);}
    free(old);PQclear(r);return ok;
  }
  PQclear(r);
  r=PQexec(db,"SELECT count(*) FROM nova_perp_checkpoint");
  bool empty=r&&PQresultStatus(r)==PGRES_TUPLES_OK&&!strcmp(PQgetvalue(r,0,0),"0");PQclear(r);
  if(empty)saved_seq=saved_capture=0;
  return empty;
}
static bool persist(const NEngine *e) {
  if(e->event_seq<saved_seq||e->event_seq-saved_seq>N_EVENTS)return false;
  if(!command("BEGIN"))return false;
  bool ok=true;
  for(uint64_t s=saved_seq+1;s<=e->event_seq&&ok;s++) {
    const NEvent *v=&e->events[(s-1)%N_EVENTS];json_object *o=n_event_detail(e,v);
    char seq[32],at[32];snprintf(seq,sizeof(seq),"%llu",(unsigned long long)v->seq);snprintf(at,sizeof(at),"%llu",(unsigned long long)v->at_ms);
    const char *values[]={seq,at,json_object_to_json_string_ext(o,JSON_C_TO_STRING_PLAIN)};
    PGresult *r=PQexecParams(db,"INSERT INTO nova_perp_events(seq,at_ms,payload) VALUES($1,$2,$3::jsonb)",3,NULL,values,NULL,NULL,0);
    ok=r&&PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);json_object_put(o);
  }
  if(ok&&e->ext.capture_seq>saved_capture) {
    json_object *samples=json_object_new_array();
    uint64_t start=saved_capture+1;
    if(e->ext.capture_seq-start>=N_CAPTURE)start=e->ext.capture_seq-N_CAPTURE+1;
    for(uint64_t seq=start;seq<=e->ext.capture_seq;seq++) {
      const NCapture *v=&e->ext.captures[(seq-1)%N_CAPTURE];
      json_object *row=json_object_new_object();
      json_object_object_add(row,"seq",json_object_new_int64((int64_t)seq));
      json_object_object_add(row,"at_ms",json_object_new_int64((int64_t)v->at_ms));
      json_object_object_add(row,"payload",n_capture_json(v));json_object_array_add(samples,row);
    }
    const char *values[]={json_object_to_json_string_ext(samples,JSON_C_TO_STRING_PLAIN)};
    PGresult *r=PQexecParams(db,"INSERT INTO nova_market_samples SELECT * FROM jsonb_to_recordset($1::jsonb) AS x(seq bigint,at_ms bigint,payload jsonb)",1,NULL,values,NULL,NULL,0);
    ok=r&&PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);json_object_put(samples);
  }
  if(ok) {
    char version[16];snprintf(version,sizeof(version),"%u",e->version);
    const char *values[]={(const char *)e,version};int lengths[]={(int)N_CHECKPOINT_BYTES,0},formats[]={1,0};Oid types[]={17,23};
    PGresult *r=PQexecParams(db,"INSERT INTO nova_perp_checkpoint(id,version,state) VALUES(1,$2,$1) ON CONFLICT(id) DO UPDATE SET version=EXCLUDED.version,state=EXCLUDED.state",2,types,values,lengths,formats,0);
    ok=r&&PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);
  }
  if(ok) {
    char at[32],value[64];snprintf(at,sizeof(at),"%llu",(unsigned long long)(e->now_ms/10000*10000));snprintf(value,sizeof(value),"%.10f",e->equity);
    const char *values[]={at,value};PGresult *r=PQexecParams(db,"INSERT INTO nova_perp_equity VALUES($1,$2) ON CONFLICT(at_ms) DO UPDATE SET value=EXCLUDED.value",2,NULL,values,NULL,NULL,0);
    ok=r&&PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);
  }
  if(ok)ok=command("COMMIT");else command("ROLLBACK");
  if(ok){saved_seq=e->event_seq;saved_capture=e->ext.capture_seq;}
  return ok;
}
bool n_save(const NEngine *e){return db&&persist(e);}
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
