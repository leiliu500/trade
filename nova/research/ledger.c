#include "research.h"

static bool counters(json_object *group, int asset, RStats *out) {
  json_object *agents = n_member(group,"performance");
  if (strcmp(n_string(group,"asset"),n_groups[asset]) ||
      !json_object_is_type(agents,json_type_array) || json_object_array_length(agents)!=2)
    return false;
  RStats totals = {0};
  for (int i=0; i<2; ++i) {
    json_object *a = json_object_array_get_idx(agents,i);
    json_object *entry = n_member(a,"entry_rule_performance");
    double closed = r_number(a,"closed"), wins = r_number(a,"wins");
    if (r_number(a,"agent") != i || !json_object_get_boolean(n_member(entry,"history_complete")) ||
        !(0 <= wins && wins <= closed && closed <= 1e12 && floor(wins)==wins && floor(closed)==closed))
      return false;
    totals.closed += (int64_t)closed;
    totals.wins += (int64_t)wins;
    totals.net += r_number(a,"net");
    totals.gross += r_number(a,"gross");
    totals.funding -= r_number(a,"funding");
  }
  /* NOVA's reported fees may include an open entry. Recover only closed fees. */
  totals.fees = totals.gross + totals.funding - totals.net;
  if (!isfinite(totals.fees) || totals.fees < -1e-6) return false;
  totals.fees = fmax(0,totals.fees);
  *out = totals;
  return true;
}

bool r_baseline(RRun *run, json_object *state, uint64_t now) {
  double ts = r_number(state,"now_ms");
  json_object *groups = n_member(state,"groups");
  if (strcmp(n_string(state,"ledger"),"nova_perp_v2") || !isfinite(ts) || ts <= 0 ||
      fabs(ts-(double)now)>10000 || ts <= run->end ||
      !json_object_get_boolean(n_member(state,"storage_ok")) ||
      !json_object_is_type(groups,json_type_array) || json_object_array_length(groups)!=N_GROUPS)
    return false;
  RCosts costs = {.capital=r_number(state,"capital"), .crypto_size=r_number(state,"crypto_size"),
                  .fee=r_number(state,"crypto_fee_bps")/10000, .slip=r_number(state,"slippage_bps")/10000,
                  .option_fee=r_number(state,"option_fee_per_contract")};
  if (!(costs.capital > 0 && costs.capital < 1e12 && costs.crypto_size > 0 &&
        costs.fee >= 0 && costs.fee < 1 && costs.slip >= 0 && costs.slip < 1 && costs.option_fee >= 0))
    return false;
  if (run->start && memcmp(&costs,&run->costs,sizeof(costs))) return false;
  RStats totals[N_GROUPS];
  for (int i=0; i<N_GROUPS; ++i) {
    if (!counters(json_object_array_get_idx(groups,i),i,&totals[i])) return false;
    RStats before = run->baseline[i];
    int64_t dw = totals[i].wins-before.wins, dc = totals[i].closed-before.closed;
    if (dw<0 || dw>dc || (dc==0 && fabs(totals[i].net-before.net)>1e-7)) return false;
  }
  if (!run->start) {
    run->start = (uint64_t)ts;
    run->version = R_VERSION;
    run->costs = costs;
    memcpy(run->anchor,totals,sizeof(totals));
    for (int i=0; i<N_GROUPS; ++i) r_init(&run->books[i],i,costs.capital);
  }
  run->end = (uint64_t)ts;
  memcpy(run->baseline,totals,sizeof(totals));
  return true;
}

#define ADD(o,k,v) json_object_object_add((o),(k),(v))
#define STR(o,k,v) ADD(o,k,json_object_new_string(v))
#define NUM(o,k,v) ADD(o,k,isfinite((double)(v)) ? json_object_new_double(v) : NULL)
#define BOOL(o,k,v) ADD(o,k,json_object_new_boolean(v))

static json_object *stats_json(RStats s) {
  json_object *o = json_object_new_object();
  NUM(o,"closed",s.closed);
  NUM(o,"wins",s.wins);
  NUM(o,"net",s.net);
  NUM(o,"gross",s.gross);
  NUM(o,"fees",s.fees);
  NUM(o,"funding",s.funding);
  NUM(o,"adjustment",s.adjustment);
  return o;
}

static json_object *trade_json(const RTrade *t) {
  json_object *row = stats_json(t->result);
  NUM(row,"at",t->at);
  NUM(row,"opened",t->opened);
  NUM(row,"qty",t->qty);
  STR(row,"instrument",t->instrument);
  STR(row,"reason",t->reason);
  return row;
}

json_object *r_book_json(const RBook *b, const RCosts *c) {
  json_object *row = json_object_new_object(), *metrics = json_object_new_object();
  STR(row,"asset",r_asset[b->asset]);
  STR(row,"strategy",r_strategy[b->asset]);
  STR(row,"reason",b->reason);
  NUM(row,"samples",b->samples);
  NUM(row,"gaps",b->gaps);
  NUM(row,"at",b->at);
  NUM(row,"drawdown",b->drawdown);
  NUM(row,"capital",c->capital);
  BOOL(row,"pending",b->pending_ms!=0);
  BOOL(row,"halted",b->halted);
  BOOL(row,"uncertain",b->uncertain);
  ADD(row,"results",stats_json(b->results));
  if (b->marked) NUM(row,"marked",b->open_net);
  else ADD(row,"marked",NULL);
  const RPosition *p = &b->pos;
  if (p->at) {
    json_object *pos = json_object_new_object();
    NUM(pos,"at",p->at);
    NUM(pos,"size",p->size);
    NUM(pos,"qty",p->qty);
    STR(pos,"instrument",p->instrument);
    STR(pos,"exit",p->exit);
    if (p->side) {
      NUM(pos,"stop",p->stop);
      NUM(pos,"fill",p->fill);
      NUM(pos,"margin",p->margin);
    }
    ADD(row,"position",pos);
  } else ADD(row,"position",NULL);
  for (unsigned i=0; i<b->nmetrics; ++i) {
    const RMetric *m = &b->metrics[i];
    if (m->boolean) BOOL(metrics,m->name,m->value!=0);
    else if (isinf(m->value)) STR(metrics,m->name,"∞");
    else NUM(metrics,m->name,m->value);
  }
  ADD(row,"metrics",metrics);
  json_object *recent = json_object_new_array();
  for (int i=0; i<R_RECENT && b->recent[i].at; ++i)
    json_object_array_add(recent,trade_json(&b->recent[i]));
  ADD(row,"recent",recent);
  return row;
}

json_object *r_report(const RRun *run) {
  json_object *o = json_object_new_object(), *assets = json_object_new_object();
  STR(o,"revision","native-v1");
  NUM(o,"start",run->start);
  NUM(o,"end",run->end);
  json_object *costs = json_object_new_object();
  NUM(costs,"fee",run->costs.fee);
  NUM(costs,"slip",run->costs.slip);
  NUM(costs,"option_fee",run->costs.option_fee);
  NUM(costs,"crypto_size",run->costs.crypto_size);
  ADD(o,"costs",costs);
  for (int i=0; i<N_GROUPS; ++i) {
    const RBook *b = &run->books[i];
    json_object *row = r_book_json(b,&run->costs);
    RStats base = run->baseline[i], start = run->anchor[i];
    RStats current = {.closed=base.closed-start.closed, .wins=base.wins-start.wins,
                      .net=base.net-start.net, .gross=base.gross-start.gross,
                      .fees=base.fees-start.fees, .funding=base.funding-start.funding};
    ADD(row,"existing",stats_json(current));
    ADD(row,"lifetime",stats_json(base));
    if (current.closed && b->results.closed && !b->uncertain)
      NUM(row,"difference",b->results.net-current.net);
    else ADD(row,"difference",NULL);
    ADD(assets,r_asset[i],row);
  }
  ADD(o,"assets",assets);
  return o;
}

static bool sql(sqlite3 *db, const char *statement) {
  return sqlite3_exec(db,statement,NULL,NULL,NULL)==SQLITE_OK;
}

bool r_restore(sqlite3 *db, RRun *run) {
  if (!sql(db,"CREATE TABLE IF NOT EXISTS run(id INTEGER PRIMARY KEY, snapshot BLOB NOT NULL);"
              "CREATE TABLE IF NOT EXISTS closes(asset TEXT, at INTEGER, trade TEXT NOT NULL,"
              " PRIMARY KEY(asset,at));")) return false;
  sqlite3_stmt *st = NULL;
  if (sqlite3_prepare_v2(db,"SELECT snapshot FROM run WHERE id=1",-1,&st,NULL)!=SQLITE_OK)
    return false;
  int rc = sqlite3_step(st);
  bool ok = rc == SQLITE_DONE;
  if (ok) memset(run,0,sizeof(*run));
  if (rc == SQLITE_ROW && sqlite3_column_bytes(st,0)==sizeof(*run)) {
    memcpy(run,sqlite3_column_blob(st,0),sizeof(*run));
    ok = run->version==R_VERSION && run->start && run->start<=run->end && run->costs.capital>0;
    for (int i=0; ok && i<N_GROUPS; ++i) {
      const RBook *b = &run->books[i];
      ok = b->asset==i && b->interest_count<=150 && b->nmetrics<=R_METRICS &&
           b->pos.basket.count<=3 && b->pending.count<=3 && b->at<=run->end &&
           b->results.closed>=b->results.wins && b->results.wins>=0 && isfinite(b->results.net);
      for (unsigned j=0; ok && j<b->pos.basket.count; ++j)
        ok = b->pos.basket.spreads[j].count==(i==SPY ? 2U : 4U);
    }
  }
  sqlite3_finalize(st);
  return ok;
}

bool r_save(sqlite3 *db, const RRun *run) {
  if (!sql(db,"BEGIN IMMEDIATE")) return false;
  sqlite3_stmt *st = NULL;
  bool ok = sqlite3_prepare_v2(db,"INSERT OR REPLACE INTO run VALUES(1,?)",-1,&st,NULL)==SQLITE_OK &&
            sqlite3_bind_blob(st,1,run,sizeof(*run),SQLITE_STATIC)==SQLITE_OK &&
            sqlite3_step(st)==SQLITE_DONE;
  sqlite3_finalize(st);
  for (int i=0; ok && i<N_GROUPS; ++i) {
    const RTrade *trade = &run->books[i].recent[0];
    if (!trade->at) continue;
    json_object *row = trade_json(trade);
    ok = sqlite3_prepare_v2(db,"INSERT OR IGNORE INTO closes VALUES(?,?,?)",-1,&st,NULL)==SQLITE_OK &&
         sqlite3_bind_text(st,1,r_asset[i],-1,SQLITE_STATIC)==SQLITE_OK &&
         sqlite3_bind_int64(st,2,(sqlite3_int64)trade->at)==SQLITE_OK &&
         sqlite3_bind_text(st,3,json_object_to_json_string(row),-1,SQLITE_STATIC)==SQLITE_OK &&
         sqlite3_step(st)==SQLITE_DONE;
    sqlite3_finalize(st);
    json_object_put(row);
  }
  if (ok && sql(db,"COMMIT")) return true;
  sql(db,"ROLLBACK");
  return false;
}
