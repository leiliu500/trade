#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static bool sql(PGconn *db,const char *query,int n,const char *const *params) {
    PGresult *r=PQexecParams(db,query,n,NULL,params,NULL,NULL,0);
    bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;
    if(!ok)fprintf(stderr,"Database operation failed: %s\n",PQresultErrorMessage(r));
    PQclear(r);return ok;
}
bool db_open(App *a,const char *url) {
    a->db=PQconnectdb(url);
    if(PQstatus(a->db)!=CONNECTION_OK){fprintf(stderr,"Database connection failed\n");return false;}
    /* One writer owns the paper-session lifecycle. */
    PGresult *lock=PQexec(a->db,"SELECT pg_try_advisory_lock(74019321)");
    bool held=PQresultStatus(lock)==PGRES_TUPLES_OK&&PQntuples(lock)==1&&!strcmp(PQgetvalue(lock,0,0),"t");PQclear(lock);
    if(!held){fprintf(stderr,"Another engine already owns this database\n");return false;}
    if(!sql(a->db,"SET statement_timeout='5s'",0,NULL))return false;
    FILE *f=fopen("db/schema.sql","rb");if(!f){perror("db/schema.sql");return false;}
    char schema[16384];size_t n=fread(schema,1,sizeof(schema)-1,f);fclose(f);schema[n]=0;
    PGresult *r=PQexec(a->db,schema);bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);if(!ok)return false;
    if(!sql(a->db,"UPDATE sessions SET status='interrupted', ended_at=now() WHERE status='running'",0,NULL))return false;
    json_object *s=app_snapshot(a,false),*cfg=NULL;json_object_object_get_ex(s,"config",&cfg);
    const char *params[]={a->mode,json_object_to_json_string_ext(cfg,JSON_C_TO_STRING_PLAIN)};
    r=PQexecParams(a->db,"INSERT INTO sessions(mode,config) VALUES($1,$2::jsonb) RETURNING id",2,NULL,params,NULL,NULL,0);
    ok=PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r)==1;
    if(ok)a->session=strtoll(PQgetvalue(r,0,0),NULL,10);
    PQclear(r);json_object_put(s);a->db_ok=ok;return ok;
}
bool db_save(App *a) {
    if(!a->db)return true;
    if(a->engine.fill_seq-a->saved_fills>LOG_CAP || a->engine.event_seq-a->saved_events>LOG_CAP) {
        fprintf(stderr,"Audit ring overrun; refusing an incomplete ledger snapshot\n");a->db_ok=false;return false;
    }
    char session[32],ts[32],equity[48],realized[48],dd[48];
    snprintf(session,sizeof(session),"%lld",(long long)a->session);snprintf(ts,sizeof(ts),"%lld",(long long)a->engine.now);
    snprintf(equity,sizeof(equity),"%.17g",a->engine.equity);snprintf(realized,sizeof(realized),"%.17g",a->engine.realized);
    snprintf(dd,sizeof(dd),"%.17g",100*(a->engine.peak-a->engine.equity)/a->engine.peak);
    json_object *s=app_snapshot(a,false),*markets=NULL;json_object_object_get_ex(s,"markets",&markets);
    bool ok=sql(a->db,"BEGIN",0,NULL);
    const char *p[]={session,ts,equity,realized,dd,json_object_to_json_string_ext(markets,JSON_C_TO_STRING_PLAIN)};
    if(ok)ok=sql(a->db,"INSERT INTO samples VALUES($1,$2,$3,$4,$5,$6::jsonb) ON CONFLICT DO NOTHING",6,p);
    const char *tables[]={"fills","events"};uint64_t saved[]={a->saved_fills,a->saved_events};
    for(int k=0;ok&&k<2;k++) {
        json_object *arr=NULL;json_object_object_get_ex(s,tables[k],&arr);
        for(size_t i=0;ok&&i<json_object_array_length(arr);i++) {
            json_object *v=json_object_array_get_idx(arr,i),*seq=NULL,*time=NULL;
            json_object_object_get_ex(v,"seq",&seq);json_object_object_get_ex(v,"timestamp",&time);
            if((uint64_t)json_object_get_int64(seq)<=saved[k])continue;
            char sequence[32],stamp[32];snprintf(sequence,sizeof(sequence),"%lld",(long long)json_object_get_int64(seq));
            snprintf(stamp,sizeof(stamp),"%lld",(long long)json_object_get_int64(time));
            const char *args[]={session,sequence,stamp,json_object_to_json_string_ext(v,JSON_C_TO_STRING_PLAIN)};
            ok=sql(a->db,k==0?"INSERT INTO fills VALUES($1,$2,$3,$4::jsonb) ON CONFLICT DO NOTHING":"INSERT INTO events VALUES($1,$2,$3,$4::jsonb) ON CONFLICT DO NOTHING",4,args);
        }
    }
    const char *latest[]={session,json_object_to_json_string_ext(s,JSON_C_TO_STRING_PLAIN)};
    if(ok)ok=sql(a->db,"UPDATE sessions SET latest=$2::jsonb WHERE id=$1",2,latest);
    if(ok)ok=sql(a->db,"COMMIT",0,NULL);else sql(a->db,"ROLLBACK",0,NULL);
    if(ok){a->saved_fills=a->engine.fill_seq;a->saved_events=a->engine.event_seq;}
    json_object_put(s);a->db_ok=ok;return ok;
}
void db_close(App *a,const char *status) {
    if(!a->db)return;
    if(a->session && PQstatus(a->db)==CONNECTION_OK) {
        char id[32];snprintf(id,sizeof(id),"%lld",(long long)a->session);
        const char *p[]={id,status};sql(a->db,"UPDATE sessions SET status=$2,ended_at=now() WHERE id=$1",2,p);
    }
    PQfinish(a->db);a->db=NULL;
}
json_object *db_sessions(App *a) {
    if(!a->db)return json_object_new_array();
    PGresult *r=PQexec(a->db,"SELECT COALESCE(json_agg(t),'[]'::json) FROM (SELECT id,started_at,ended_at,mode,status,latest->'net_pnl' AS net_pnl FROM sessions ORDER BY id DESC LIMIT 50) t");
    json_object *o=PQresultStatus(r)==PGRES_TUPLES_OK?json_tokener_parse(PQgetvalue(r,0,0)):NULL;PQclear(r);return o;
}
json_object *db_session(App *a,const char *id) {
    if(!a->db)return NULL;
    const char *p[]={id};
    PGresult *r=PQexecParams(a->db,"SELECT latest || jsonb_build_object('status',status,'history',COALESCE((SELECT jsonb_agg(h ORDER BY h.timestamp) FROM (SELECT ts_ms AS timestamp,equity,realized,drawdown FROM samples WHERE session_id=$1 ORDER BY ts_ms DESC LIMIT 300) h),'[]'::jsonb)) FROM sessions WHERE id=$1",1,NULL,p,NULL,NULL,0);
    json_object *o=PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r)==1?json_tokener_parse(PQgetvalue(r,0,0)):NULL;PQclear(r);return o;
}
