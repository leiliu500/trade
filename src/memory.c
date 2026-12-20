#include "perp.h"
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int sql(sqlite3 *db,const char *s) {return sqlite3_exec(db,s,NULL,NULL,NULL)==SQLITE_OK?0:-1;}
static int attribution_schema(sqlite3 *db) {
    const char *names[]={"entry_agent","decision_agent","ai_influence","policy_version"};
    const char *changes[]={"ALTER TABLE fills ADD COLUMN entry_agent TEXT NOT NULL DEFAULT 'unknown'","ALTER TABLE fills ADD COLUMN decision_agent TEXT NOT NULL DEFAULT 'unknown'","ALTER TABLE fills ADD COLUMN ai_influence TEXT NOT NULL DEFAULT 'not_recorded'","ALTER TABLE fills ADD COLUMN policy_version INTEGER NOT NULL DEFAULT 0"};
    for(unsigned n=0;n<4;n++) {
        sqlite3_stmt *s=NULL;bool found=false;
        if(sqlite3_prepare_v2(db,"PRAGMA table_info(fills)",-1,&s,NULL)!=SQLITE_OK)return -1;
        int row;
        while((row=sqlite3_step(s))==SQLITE_ROW)if(!strcmp((const char *)sqlite3_column_text(s,1),names[n]))found=true;
        sqlite3_finalize(s);
        if(row!=SQLITE_DONE||(!found&&sql(db,changes[n])))return -1;
    }
    return sql(db,"UPDATE fills SET entry_agent=CASE WHEN skill='ai' THEN 'ai' WHEN skill IN ('pulse','recoil','explore') THEN 'deterministic' ELSE 'unknown' END WHERE entry_agent='unknown'; UPDATE fills SET decision_agent=CASE WHEN kind='open' THEN entry_agent WHEN kind='close' AND reason IN ('stop_loss','take_profit','time_exit','risk_limit') THEN 'deterministic' ELSE 'unknown' END WHERE decision_agent='unknown';");
}
int memory_open(Memory *m,const char *path,const char *source,const Config *c,Engine *e,char *err,size_t cap) {
    memset(m,0,sizeof(*m));m->lock_fd=-1;
    if(!strncmp(path,"postgresql://",13)||!strncmp(path,"postgres://",11))return pg_memory_open(m,path,source,c,e,err,cap);
    if(strcmp(path,":memory:")) {
        char lock[512];snprintf(lock,sizeof(lock),"%s.lock",path);
        m->lock_fd=open(lock,O_CREAT|O_RDWR,0600);
        if(m->lock_fd<0||flock(m->lock_fd,LOCK_EX|LOCK_NB)) {snprintf(err,cap,"database is in use or lock path unavailable");goto fail;}
    }
    if(sqlite3_open_v2(path,&m->db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE,NULL)!=SQLITE_OK)goto dbfail;
    sqlite3_busy_timeout(m->db,1000);
    if(sql(m->db,"PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; CREATE TABLE IF NOT EXISTS identity(id INTEGER PRIMARY KEY CHECK(id=1),version INTEGER,symbol TEXT,source TEXT,initial_balance REAL); CREATE TABLE IF NOT EXISTS state(id INTEGER PRIMARY KEY CHECK(id=1),payload BLOB NOT NULL); CREATE TABLE IF NOT EXISTS decisions(id INTEGER PRIMARY KEY,time_ms INTEGER,reason TEXT,kind INTEGER,decision_ns INTEGER,equity REAL); CREATE TABLE IF NOT EXISTS fills(id INTEGER PRIMARY KEY,time_ms INTEGER,kind TEXT,side INTEGER,skill TEXT,price REAL,qty REAL,fee REAL,net REAL,reason TEXT);"))goto dbfail;
    if(attribution_schema(m->db))goto dbfail;
    sqlite3_stmt *s=NULL;
    if(sqlite3_prepare_v2(m->db,"SELECT version,symbol,source,initial_balance FROM identity WHERE id=1",-1,&s,NULL)!=SQLITE_OK)goto dbfail;
    int row=sqlite3_step(s);
    if(row==SQLITE_ROW) {
        bool match=sqlite3_column_int(s,0)==STATE_VERSION&&sqlite3_column_text(s,1)&&sqlite3_column_text(s,2)&&
            !strcmp((const char *)sqlite3_column_text(s,1),c->symbol)&&!strcmp((const char *)sqlite3_column_text(s,2),source)&&
            sqlite3_column_double(s,3)==c->initial_balance;
        sqlite3_finalize(s);s=NULL;
        if(!match) {snprintf(err,cap,"database identity differs (symbol/source/balance/version); choose a new DB");goto fail;}
    } else if(row==SQLITE_DONE) {
        sqlite3_finalize(s);s=NULL;
        if(sqlite3_prepare_v2(m->db,"INSERT INTO identity VALUES(1,?,?,?,?)",-1,&s,NULL)!=SQLITE_OK)goto dbfail;
        sqlite3_bind_int(s,1,STATE_VERSION);sqlite3_bind_text(s,2,c->symbol,-1,SQLITE_TRANSIENT);
        sqlite3_bind_text(s,3,source,-1,SQLITE_TRANSIENT);sqlite3_bind_double(s,4,c->initial_balance);
        row=sqlite3_step(s);sqlite3_finalize(s);s=NULL;if(row!=SQLITE_DONE)goto dbfail;
    } else {sqlite3_finalize(s);goto dbfail;}
    if(sqlite3_prepare_v2(m->db,"SELECT payload FROM state WHERE id=1",-1,&s,NULL)!=SQLITE_OK)goto dbfail;
    row=sqlite3_step(s);
    if(row==SQLITE_ROW) {
        if(sqlite3_column_bytes(s,0)!=(int)sizeof(*e)) {sqlite3_finalize(s);snprintf(err,cap,"state ABI changed; use a new DB");goto fail;}
        memcpy(e,sqlite3_column_blob(s,0),sizeof(*e));
        if(e->version!=STATE_VERSION||!isfinite(e->balance)||e->side<-1||e->side>1||e->entry_skill<0||e->entry_skill>=SKILLS) {sqlite3_finalize(s);snprintf(err,cap,"invalid saved state");goto fail;}
    } else if(row!=SQLITE_DONE) {sqlite3_finalize(s);goto dbfail;}
    sqlite3_finalize(s);return 0;
dbfail:snprintf(err,cap,"memory error: %s",m->db?sqlite3_errmsg(m->db):"open failed");
fail:memory_close(m);return -1;
}
int memory_save(Memory *m,const Engine *e,const Tick *t,const Event *v) {
    if(m->pg)return pg_memory_save(m,e,t,v);
    sqlite3_stmt *s=NULL;int rc=-1;
    if(sql(m->db,"BEGIN IMMEDIATE"))return -1;
    if(sqlite3_prepare_v2(m->db,"INSERT OR REPLACE INTO state VALUES(1,?)",-1,&s,NULL)!=SQLITE_OK)goto done;
    sqlite3_bind_blob(s,1,e,sizeof(*e),SQLITE_TRANSIENT);if(sqlite3_step(s)!=SQLITE_DONE)goto done;
    sqlite3_finalize(s);s=NULL;
    if(sqlite3_prepare_v2(m->db,"INSERT INTO decisions(time_ms,reason,kind,decision_ns,equity) VALUES(?,?,?,?,?)",-1,&s,NULL)!=SQLITE_OK)goto done;
    sqlite3_bind_int64(s,1,(sqlite3_int64)t->time_ms);sqlite3_bind_text(s,2,v->reason,-1,SQLITE_TRANSIENT);
    sqlite3_bind_int(s,3,v->kind);sqlite3_bind_int64(s,4,(sqlite3_int64)v->decision_ns);sqlite3_bind_double(s,5,engine_equity(e,e->last_mark));
    if(sqlite3_step(s)!=SQLITE_DONE)goto done;
    sqlite3_finalize(s);s=NULL;
    if(v->kind) {
        if(sqlite3_prepare_v2(m->db,"INSERT INTO fills(time_ms,kind,side,skill,price,qty,fee,net,reason,entry_agent,decision_agent,ai_influence,policy_version) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)",-1,&s,NULL)!=SQLITE_OK)goto done;
        sqlite3_bind_int64(s,1,(sqlite3_int64)v->time_ms);sqlite3_bind_text(s,2,v->kind==1?"open":"close",-1,SQLITE_STATIC);
        sqlite3_bind_int(s,3,v->side);sqlite3_bind_text(s,4,skill_name(v->skill),-1,SQLITE_STATIC);
        sqlite3_bind_double(s,5,v->price);sqlite3_bind_double(s,6,v->qty);sqlite3_bind_double(s,7,v->fee);sqlite3_bind_double(s,8,v->net);
        sqlite3_bind_text(s,9,v->reason,-1,SQLITE_TRANSIENT);
        sqlite3_bind_text(s,10,agent_name(v->entry_agent),-1,SQLITE_STATIC);sqlite3_bind_text(s,11,agent_name(v->decision_agent),-1,SQLITE_STATIC);
        sqlite3_bind_text(s,12,ai_influence_name(v->ai_influence),-1,SQLITE_STATIC);sqlite3_bind_int64(s,13,v->policy_version);if(sqlite3_step(s)!=SQLITE_DONE)goto done;
        sqlite3_finalize(s);s=NULL;
    }
    if(sql(m->db,"COMMIT"))goto done;
    rc=0;
done:if(s)sqlite3_finalize(s);if(rc)sql(m->db,"ROLLBACK");return rc;
}
void memory_close(Memory *m) {if(m->pg)PQfinish(m->pg);if(m->db)sqlite3_close(m->db);if(m->lock_fd>=0)close(m->lock_fd);m->pg=NULL;m->db=NULL;m->lock_fd=-1;}
static int print_row(void *ctx,int n,char **values,char **names) {
    (void)ctx;for(int i=0;i<n;i++)printf("%s=%s%s",names[i],values[i]?values[i]:"null",i==n-1?"\n":" ");return 0;
}
int memory_report(const char *path) {
    if(!strncmp(path,"postgresql://",13)||!strncmp(path,"postgres://",11))return pg_memory_report(path);
    sqlite3 *db=NULL;if(sqlite3_open_v2(path,&db,SQLITE_OPEN_READONLY,NULL)!=SQLITE_OK) {fprintf(stderr,"cannot read memory: %s\n",db?sqlite3_errmsg(db):"open failed");if(db)sqlite3_close(db);return -1;}
    const char *query="SELECT symbol,source,initial_balance FROM identity; SELECT kind,COUNT(*) AS count,SUM(fee) AS fees,SUM(net) AS net_closed_pnl FROM fills GROUP BY kind; SELECT reason,COUNT(*) AS count FROM decisions GROUP BY reason ORDER BY count DESC; SELECT time_ms,kind,side,skill,price,qty,net,reason FROM fills ORDER BY id DESC LIMIT 10;";
    int rc=sqlite3_exec(db,query,print_row,NULL,NULL);sqlite3_close(db);return rc==SQLITE_OK?0:-1;
}
