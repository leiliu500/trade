// Exercise the real worker queries using session-local PostgreSQL tables.
// This test never calls begin_run or changes the live ledger.
#include "../core/service.c"
#define main model_regression_entry
#include "model.c"
#undef main

static void populate(int i,Time start){
    sample_history(i?7:0,i?-1:1);
    Json *context=research_context(&hub.specs[i],&hub.limits);
    PGresult *copy=PQexec(hub.db,"COPY research_frames(run,symbol,ms,frame) FROM STDIN");
    assert(PQresultStatus(copy)==PGRES_COPY_IN);
    PQclear(copy);
    for(int k=0;k<BATCH_ROWS;k++){
        Frame *f=&history[k];
        f->now=start+1000*k;f->book.stamp=f->now-30;
        f->end=(f->now/HOUR+1)*HOUR;
        if(i&&k>=TRAIN_ROWS+TEST_ROWS) f->x[7]*=-1;
        Json *row=frame_json(f);
        json_object_object_add(row,"context",json_object_get(context));
        char *line=NULL;
        assert(asprintf(&line,"%d\t%s\t%lld\t%s\n",k<TRAIN_ROWS?101:102,symbols[i],
            (long long)f->now,json_object_to_json_string_ext(row,JSON_C_TO_STRING_PLAIN))>0);
        assert(PQputCopyData(hub.db,line,(int)strlen(line))==1);
        free(line);json_object_put(row);
    }
    assert(PQputCopyEnd(hub.db,NULL)==1);
    PGresult *done=PQgetResult(hub.db);
    assert(done&&PQresultStatus(done)==PGRES_COMMAND_OK);
    PQclear(done);assert(!PQgetResult(hub.db));
    json_object_put(context);
}
static void restart(Batch *b){
    free(b->context);memset(b,0,sizeof *b);
}
int main(void){
    Desk d=fresh();
    hub.db=PQconnectdb("connect_timeout=5 options='-c statement_timeout=10000'");
    assert(PQstatus(hub.db)==CONNECTION_OK);
    assert(command("CREATE TEMP TABLE research_frames(run bigint,symbol text,ms bigint,frame jsonb,"
        "PRIMARY KEY(run,symbol,ms)); CREATE TEMP TABLE research_trials(run bigint,symbol text,"
        "through_ms bigint,result jsonb,PRIMARY KEY(run,symbol,through_ms));"
        "CREATE INDEX ON research_frames(symbol,ms,run)",0,NULL));
    snprintf(hub.run,sizeof hub.run,"102");
    hub.limits=d.cfg;
    for(int i=0;i<NPAIR;i++) hub.specs[i]=d.pairs[i].contract;
    Time start=utc_ms()-BATCH_ROWS*1000LL-60000;
    for(int i=0;i<NPAIR;i++) populate(i,start);
    // Same timestamp, incompatible assumptions, newer run: it must be ignored.
    assert(command("INSERT INTO research_frames SELECT 103,symbol,ms,"
        "jsonb_set(frame,'{context,tick}','0.02'::jsonb) FROM research_frames "
        "WHERE run=101 AND ms=(SELECT min(ms) FROM research_frames)",0,NULL));
    Batch *b=calloc(1,sizeof *b);
    assert(b);
    for(int i=0;i<NPAIR;i++){
        assert(research_step(hub.db,i,b)&&b->count==900);
        assert(research_step(hub.db,i,b)&&b->count==3600);
        Model frozen=b->preview.model;
        // Different limits cannot mix with the compatible unfinished batch.
        hub.limits.fee_bp++;
        assert(research_step(hub.db,i,b)&&!b->count);
        hub.limits.fee_bp--;
        restart(b);
        assert(research_step(hub.db,i,b)&&b->count==900);
        assert(research_step(hub.db,i,b)&&b->count==3600);
        assert(!memcmp(&frozen,&b->preview.model,sizeof frozen));
        assert(research_step(hub.db,i,b)&&b->count==7200);
        assert(research_step(hub.db,i,b)&&b->count==TRAIN_ROWS);
        assert(!hub.progress[i].tested&&!hub.progress[i].approved);
        assert(research_step(hub.db,i,b)&&!b->count);
        assert(hub.outcome[i].validated&&hub.outcome[i].approved==(i==0));
        Time consumed=hub.outcome[i].tested;
        restart(b);
        assert(research_step(hub.db,i,b)&&!b->count&&b->cursor==consumed);
        restart(b);
    }
    d.now=start+(BATCH_ROWS-1)*1000LL+5000;
    data_pump(&d);
    assert(using_model(d.pairs,d.now)&&!using_model(d.pairs+1,d.now));
    PGresult *r=PQexec(hub.db,"SELECT count(*) FROM research_trials");
    assert(PQresultStatus(r)==PGRES_TUPLES_OK&&!strcmp(PQgetvalue(r,0,0),"10"));
    PQclear(r);PQfinish(hub.db);free(b);
    puts("Verified cross-run recovery, context isolation, chronological checkpoints, consumed holdouts and independent promotion");
}
