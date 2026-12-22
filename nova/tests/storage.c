#include "nova.h"
#include <libpq-fe.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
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
  for(int k=0;k<50;k++)n_quote(e,0,100+k*.02,100.001+k*.02,100,100,101000+k*1000,101000+k*1000);
  assert(e->positions[0].qty>0);e->halted=true;
  n_publish(e);atomic_store(&nr.workers_stop,true);n_storage_worker(NULL);assert(!atomic_load(&nr.storage_failed));n_storage_finish();
  n_init(restored,&c,200000);assert(n_restore(restored));
  assert(restored->event_seq==e->event_seq&&restored->cash==e->cash&&restored->halted);
  assert(restored->positions[0].qty==e->positions[0].qty&&!restored->assets[0].valid);
  n_storage_finish();
  c.capital+=1;n_init(restored,&c,200000);assert(!n_restore(restored));n_storage_finish();
  /* The schema contains only this test's data; keep it for inspection. */
  snprintf(query,sizeof(query),"SELECT count(*) FROM %s.nova_perp_events",schema);
  PGresult *r=PQexec(db,query);assert(PQresultStatus(r)==PGRES_TUPLES_OK&&strtoull(PQgetvalue(r,0,0),NULL,10)==e->event_seq);PQclear(r);
  printf("NOVA: checkpoint, cash, open position, events, latched risk, revalidation and changed-config rejection passed (%s)\n",schema);
  PQfinish(db);free(e);free(restored);return 0;
}
