#include "nova.h"
#include <libpq-fe.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stddef.h>
static void sql(PGconn *db,const char *q){PGresult *r=PQexec(db,q);assert(r&&PQresultStatus(r)==PGRES_COMMAND_OK);PQclear(r);}
int main(void) {
  const char *url=getenv("NOVA_TEST_DATABASE_URL");if(!url){fputs("NOVA_TEST_DATABASE_URL required (database nova_test or flux_test)\n",stderr);return 2;}
  PGconn *db=PQconnectdb(url);assert(PQstatus(db)==CONNECTION_OK);
  if(strcmp(PQdb(db),"nova_test")&&strcmp(PQdb(db),"flux_test")){PQfinish(db);return 2;}
  char schema[80],query[160],options[120];snprintf(schema,sizeof(schema),"nova_verify_%ld_%llu",(long)getpid(),(unsigned long long)n_wall());
  snprintf(query,sizeof(query),"CREATE SCHEMA %s",schema);sql(db,query);
  snprintf(options,sizeof(options),"-c search_path=%s",schema);setenv("PGOPTIONS",options,1);setenv("FLUX_DATABASE_URL",url,1);
  NConfig c;n_defaults(&c);NEngine *e=malloc(sizeof(*e)),*restored=malloc(sizeof(*e));assert(e&&restored);
  n_init(e,&c,100000);assert(n_restore(e));
  for(int k=0;k<35;k++)n_quote(e,0,100+k*.02,100.001+k*.02,100,100,101000+k*1000,101000+k*1000);
  assert(e->positions[0].qty>0);e->halted=true;
  n_publish(e);atomic_store(&nr.workers_stop,true);n_storage_worker(NULL);assert(!atomic_load(&nr.storage_failed));n_storage_finish();
  n_init(restored,&c,200000);assert(n_restore(restored));
  assert(restored->event_seq==e->event_seq&&restored->cash==e->cash&&restored->halted);
  assert(restored->positions[0].qty==e->positions[0].qty&&!restored->assets[0].valid);
  assert(restored->ext.trades[0].policy.revision==e->ext.trades[0].policy.revision);
  assert(restored->ext.trades[0].entry_price==e->positions[0].entry);
  n_storage_finish();
  snprintf(query,sizeof(query),"SELECT count(*) FROM %s.nova_market_samples",schema);
  PGresult *samples=PQexec(db,query);assert(PQresultStatus(samples)==PGRES_TUPLES_OK);
  assert(strtoull(PQgetvalue(samples,0,0),NULL,10)==e->ext.capture_seq);PQclear(samples);
  /* Replace only this isolated test checkpoint with a byte-compatible v2 prefix. */
  e->version=2;const char *values[]={(const char *)e};int lengths[]={(int)offsetof(NEngine,ext)},formats[]={1};Oid types[]={17};
  snprintf(query,sizeof(query),"UPDATE %s.nova_perp_checkpoint SET version=2,state=$1 WHERE id=1",schema);
  PGresult *legacy=PQexecParams(db,query,1,types,values,lengths,formats,0);assert(PQresultStatus(legacy)==PGRES_COMMAND_OK);PQclear(legacy);
  n_init(restored,&c,200000);assert(n_restore(restored));
  assert(restored->version==3&&restored->cash==e->cash&&restored->positions[0].qty==e->positions[0].qty);
  assert(restored->halted&&restored->event_seq==e->event_seq&&restored->ext.trades[0].strategy_version==2);
  assert(restored->ext.performance[0][0].entries==0&&restored->stats[0][0].entries==e->stats[0][0].entries);
  n_storage_finish();
  c.capital+=1;n_init(restored,&c,200000);assert(!n_restore(restored));n_storage_finish();
  /* The schema contains only this test's data; keep it for inspection. */
  snprintf(query,sizeof(query),"SELECT count(*) FROM %s.nova_perp_events",schema);
  PGresult *r=PQexec(db,query);assert(PQresultStatus(r)==PGRES_TUPLES_OK&&strtoull(PQgetvalue(r,0,0),NULL,10)==e->event_seq);PQclear(r);
  printf("NOVA: v2 migration, v3 recovery, cash, open position, sampled capture, events, latched risk and changed-config rejection passed (%s)\n",schema);
  PQfinish(db);free(e);free(restored);return 0;
}
