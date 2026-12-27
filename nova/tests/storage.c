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
  char schema[80],query[512],options[120];snprintf(schema,sizeof(schema),"nova_verify_%ld_%llu",(long)getpid(),(unsigned long long)n_wall());
  snprintf(query,sizeof(query),"CREATE SCHEMA %s",schema);sql(db,query);
  snprintf(options,sizeof(options),"-c search_path=%s",schema);setenv("PGOPTIONS",options,1);setenv("FLUX_DATABASE_URL",url,1);
  NConfig c;n_defaults(&c);NEngine *e=malloc(sizeof(*e)),*restored=malloc(sizeof(*e));assert(e&&restored);
  n_init(e,&c,100000);assert(n_restore(e));
  for(int k=20;k<900;k+=3) {
    double px=k<300?99.5:100;
    n_quote(e,0,px,px+.001,100,100,101000+k*1000,101000+k*1000);
  }
  for(int k=0;k<35;k++)n_quote(e,0,100+k*.02,100.001+k*.02,100,100,1001000+k*1000,1001000+k*1000);
  assert(e->positions[0].qty>0);e->halted=true;
  n_publish(e);atomic_store(&nr.workers_stop,true);n_storage_worker(NULL);assert(!atomic_load(&nr.storage_failed));n_storage_finish();
  n_init(restored,&c,200000);assert(n_restore(restored));
  assert(restored->event_seq==e->event_seq&&restored->cash==e->cash&&restored->halted);
  assert(restored->positions[0].qty==e->positions[0].qty&&!restored->assets[0].valid);
  assert(restored->crypto_rule_totals[0].open&&restored->crypto_rule_totals[0].stats[1][0].entries==1);
  assert(restored->trend[0].count==0);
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
  assert(restored->version==N_CHECKPOINT_VERSION&&restored->cash==e->cash&&restored->positions[0].qty==e->positions[0].qty);
  assert(restored->halted&&restored->event_seq==e->event_seq&&restored->ext.trades[0].strategy_version==2);
  assert(restored->ext.performance[0][0].entries==0&&restored->stats[0][0].entries==e->stats[0][0].entries);
  n_storage_finish();
  c.capital+=1;n_init(restored,&c,200000);assert(!n_restore(restored));n_storage_finish();
  /* The schema contains only this test's data; keep it for inspection. */
  snprintf(query,sizeof(query),"SELECT count(*) FROM %s.nova_perp_events",schema);
  PGresult *r=PQexec(db,query);assert(PQresultStatus(r)==PGRES_TUPLES_OK&&strtoull(PQgetvalue(r,0,0),NULL,10)==e->event_seq);PQclear(r);
  /* Resume is an explicit transaction; preserve balances, history and the new peak on restart. */
  c.capital-=1;n_init(restored,&c,200000);assert(n_restore(restored));
  assert(!n_resume_paper(restored)); /* migrated open position cannot be reset */
  /* Let the halted account actually exit, retaining a matching ledger. The
     synthetic v2 prefix dropped the sample sequence, so skip these captures. */
  uint64_t close_at=restored->now_ms;
  restored->ext.capture_at[0]=close_at;
  n_quote(restored,0,100,100.001,100,100,close_at+1,close_at+1);
  n_quote(restored,0,100,100.001,100,100,close_at+201,close_at+201);
  assert(!restored->positions[0].qty&&restored->stats[0][0].closed==1&&n_rule_totals_valid(restored));
  restored->cash=restored->equity=9800;restored->max_dd=2.5;
  uint64_t before=restored->event_seq;double historic=restored->stats[0][0].net;
  /* A second owner cannot obtain the live advisory lock. */
  r=PQexec(db,"SELECT pg_try_advisory_lock(734829105)");
  assert(PQresultStatus(r)==PGRES_TUPLES_OK&&!strcmp(PQgetvalue(r,0,0),"f"));PQclear(r);
  assert(n_resume_paper(restored)&&n_save(restored));n_storage_finish();
  n_init(restored,&c,300000);assert(n_restore(restored));
  assert(!restored->halted&&restored->peak==9800&&restored->cash==9800&&restored->max_dd==2.5);
  assert(restored->event_seq==before+1&&restored->stats[0][0].net==historic&&!n_resume_paper(restored));
  snprintf(query,sizeof(query),"SELECT count(*) FROM %s.nova_perp_events WHERE payload->>'kind'='risk_resume'",schema);
  r=PQexec(db,query);assert(PQresultStatus(r)==PGRES_TUPLES_OK&&!strcmp(PQgetvalue(r,0,0),"1"));PQclear(r);
  n_storage_finish();
  /* A real v3-sized checkpoint retains the entire strategy extension on upgrade. */
  *e=*restored;e->version=3;lengths[0]=(int)offsetof(NEngine,daily_risk);
  snprintf(query,sizeof(query),"UPDATE %s.nova_perp_checkpoint SET version=3,state=$1 WHERE id=1",schema);
  r=PQexecParams(db,query,1,types,values,lengths,formats,0);assert(PQresultStatus(r)==PGRES_COMMAND_OK);PQclear(r);
  n_init(restored,&c,400000);assert(n_restore(restored));
  assert(restored->version==N_CHECKPOINT_VERSION&&!restored->daily_risk.enabled);
  assert(restored->cash==e->cash&&!memcmp(&restored->ext,&e->ext,sizeof(e->ext)));
  assert(n_configure_daily_risk(restored,10));uint64_t deadline=restored->daily_risk.next_reset_ms;
  restored->cash=8700;n_tick(restored,restored->now_ms+1);assert(restored->halted);
  assert(n_save(restored));n_storage_finish();
  n_init(restored,&c,500000);assert(n_restore(restored));
  assert(restored->halted&&n_drawdown_limit(restored)==10&&restored->daily_risk.next_reset_ms==deadline);
  n_tick(restored,deadline);assert(!restored->halted&&restored->peak==8700);
  assert(n_save(restored));uint64_t renewed_seq=restored->event_seq;n_storage_finish();
  n_init(restored,&c,600000);assert(n_restore(restored));
  assert(!restored->halted&&restored->peak==8700&&restored->daily_risk.next_reset_ms==deadline+86400000);
  n_tick(restored,deadline+1);assert(restored->event_seq==renewed_seq);n_storage_finish();
  /* Full-ledger migration includes an earlier-rule close and a current-rule
     position whose entry subsequently falls out of the event ring. */
  /* Use a fresh schema: the artificial v2-prefix fixture above intentionally
     drops capture metadata while retaining the original verification tables. */
  snprintf(schema,sizeof(schema),"nova_cohorts_%ld_%llu",(long)getpid(),(unsigned long long)n_wall());
  snprintf(query,sizeof(query),"CREATE SCHEMA %s",schema);sql(db,query);
  snprintf(options,sizeof(options),"-c search_path=%s",schema);setenv("PGOPTIONS",options,1);
  n_init(restored,&c,n_wall());assert(n_restore(restored));assert(n_configure_daily_risk(restored,10));
  uint64_t base=restored->now_ms+1000;restored->market_open_ms=base;restored->market_close_ms=base+28800000;
  restored->calendar_checked_ms=base;
  NAsset option={.kind=OPTION,.group=4,.direction=1,.strike=100,.expiry_ms=base+172800000};
  strcpy(option.symbol,"QQQ261224C00100000");int instrument=n_contract(restored,&option);assert(instrument>=5);
  option.group=3;strcpy(option.symbol,"SPY261224C00100000");
  int spy=n_contract(restored,&option);assert(spy>=5&&spy!=instrument);
  base+=180000;restored->calendar_checked_ms=base;
  for(int k=-180;k<0;k++) {
    uint64_t at=base+k*1000;
    n_quote(restored,instrument,1.949,1.951,100,100,at,at);
    n_quote(restored,4,100+k*.02-.001,100+k*.02+.001,100,100,at,at);
  }
  for(int k=0;k<40;k++) {
    uint64_t at=base+k*1000;n_quote(restored,instrument,1.999,2.001,100,100,at,at);
    n_quote(restored,4,100+k*.02-.001,100+k*.02+.001,100,100,at,at);
    n_quote(restored,spy,1.999,2.001,100,100,at,at);
    n_quote(restored,3,100+k*.02-.001,100+k*.02+.001,100,100,at,at);
  }
  assert(restored->positions[3].qty>0);uint64_t spy_first=restored->ext.trades[3].entry_seq;
  assert(restored->positions[4].qty>0);uint64_t old_entry=restored->ext.trades[4].entry_seq;
  for(int k=40;k<42;k++) {
    uint64_t at=base+k*1000;
    n_quote(restored,spy,1.499,1.501,100,100,at,at);
    n_quote(restored,instrument,2.499,2.501,100,100,at,at);
  }
  assert(restored->stats[3][0].closed==1&&restored->stats[3][0].net<0);
  assert(restored->stats[4][0].closed==1);
  /* The v4 fixture represents one earlier-rule trade per underlying. */
  strcpy(restored->events[(spy_first-1)%N_EVENTS].reason,N_EARLIER_ENTRY_RULE);
  strcpy(restored->events[(old_entry-1)%N_EVENTS].reason,N_EARLIER_ENTRY_RULE);
  for(int k=42;k<100;k++) {
    uint64_t at=base+k*1000;n_quote(restored,instrument,1.999,2.001,100,100,at,at);
    n_quote(restored,4,100+k*.02-.001,100+k*.02+.001,100,100,at,at);
    n_quote(restored,spy,1.999,2.001,100,100,at,at);
    n_quote(restored,3,100+k*.02-.001,100+k*.02+.001,100,100,at,at);
  }
  assert(restored->positions[3].qty>0);uint64_t spy_open=restored->ext.trades[3].entry_seq;
  assert(restored->positions[4].qty>0);uint64_t open_entry=restored->ext.trades[4].entry_seq;
  assert(n_save(restored));n_storage_finish();*e=*restored;e->version=4;lengths[0]=(int)offsetof(NEngine,rule_totals);
  snprintf(query,sizeof(query),"UPDATE %s.nova_perp_checkpoint SET version=4,state=$1 WHERE id=1",schema);
  r=PQexecParams(db,query,1,types,values,lengths,formats,0);assert(PQresultStatus(r)==PGRES_COMMAND_OK);PQclear(r);
  n_init(restored,&c,800000);assert(n_restore(restored));assert(n_rule_totals_valid(restored));
  NStats earlier,current;n_rule_stats(restored,4,0,N_EARLIER_ENTRY_RULE,&earlier);n_rule_stats(restored,4,0,N_QQQ_TREND_RULE,&current);
  assert(earlier.closed==1&&current.closed==0&&current.entries==1&&restored->rule_totals.open);
  n_rule_stats(restored,3,0,N_EARLIER_ENTRY_RULE,&earlier);n_rule_stats(restored,3,0,N_SPY_ENTRY_RULE,&current);
  assert(earlier.closed==1&&earlier.wins==0&&earlier.net<0&&current.entries==1&&current.closed==0);
  assert(restored->cash==e->cash&&restored->positions[4].qty==e->positions[4].qty);
  assert(!memcmp(&restored->daily_risk,&e->daily_risk,sizeof(e->daily_risk)));
  for(int k=0;k<N_EVENTS+5;k++) {
    n_event(restored,0,0,0,"ai_policy","test ring eviction",0,0,0,0,0,0);
    if(k%100==0)assert(n_save(restored));
  }
  assert(restored->event_seq-open_entry>N_EVENTS&&n_save(restored));n_storage_finish();
  n_init(restored,&c,900000);assert(n_restore(restored)&&n_rule_totals_valid(restored));
  assert(restored->rule_totals.open&&restored->rule_totals.entry.seq==open_entry);
  n_rule_stats(restored,4,0,N_EARLIER_ENTRY_RULE,&earlier);assert(earlier.closed==1&&earlier.wins==1);
  assert(restored->spy_rule_totals.open&&restored->spy_rule_totals.entry.seq==spy_open);
  n_rule_stats(restored,3,0,N_EARLIER_ENTRY_RULE,&earlier);assert(earlier.closed==1&&earlier.net<0);
  /* Close the evicted entry, then restore from the v5 prefix and ledger again. */
  for(int k=100;k<102;k++) {
    uint64_t at=base+k*1000;n_quote(restored,spy,2.499,2.501,100,100,at,at);
  }
  assert(n_save(restored));n_storage_finish();
  n_init(restored,&c,950000);assert(n_restore(restored)&&n_rule_totals_valid(restored));
  n_rule_stats(restored,3,0,N_SPY_ENTRY_RULE,&current);
  assert(current.closed==1&&current.wins==1&&restored->stats[3][0].closed==2);
  assert(restored->rule_totals.open&&!restored->spy_rule_totals.open);n_storage_finish();
  /* A missing ledger entry must fail startup, never silently erase cohort losses. */
  snprintf(query,sizeof(query),"UPDATE %s.nova_perp_events SET payload=jsonb_set(payload,'{kind}','\"missing\"') WHERE seq=%llu",schema,(unsigned long long)old_entry);
  sql(db,query);n_init(restored,&c,1000000);assert(!n_restore(restored));n_storage_finish();
  snprintf(query,sizeof(query),"UPDATE %s.nova_perp_events SET payload=jsonb_set(payload,'{kind}','\"entry\"') WHERE seq=%llu",schema,(unsigned long long)old_entry);
  sql(db,query);n_init(restored,&c,1000000);assert(n_restore(restored));n_storage_finish();
  printf("NOVA: v2/v3/v4 migration, v5 recovery, full-ledger cohorts, open-entry eviction, missing-ledger rejection, cash, positions, capture, events, daily risk, lock and configuration checks passed (%s)\n",schema);
  PQfinish(db);free(e);free(restored);return 0;
}
