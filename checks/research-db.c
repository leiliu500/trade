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
static void save_manual_test(void){
    Snapshot *snapshot=calloc(1,sizeof *snapshot);assert(snapshot);
    snapshot->manual=hub.manual;snapshot->receipt_sequence=hub.manual_receipt_sequence;
    memcpy(snapshot->receipts,hub.manual_receipts,sizeof snapshot->receipts);
    Json *account=summary(&hub.manual,102);char stamp[32];
    snprintf(stamp,sizeof stamp,"%lld",(long long)hub.manual.now);
    assert(command("BEGIN",0,NULL));assert(persist_manual(snapshot,account,stamp));
    assert(command("COMMIT",0,NULL));
    hub.manual_saved=hub.manual.seq;atomic_store(&hub.manual_receipt_saved,snapshot->receipt_sequence);
    json_object_put(account);free(snapshot);
}
static void manual_database(void){
    Json *j=json_tokener_parse("{\"run\":102,\"request_id\":\"manual-db-entry-01\",\"symbol\":\"PF_XBTUSD\",\"action\":\"buy\",\"usd\":25,\"quote_ms\":10000}");
    ManualCommand cmd;assert(decode_manual(j,&cmd)==200);
    puti(j,"run",101);assert(decode_manual(j,&cmd)==409);puti(j,"run",102);
    putsj(j,"usd","25");assert(decode_manual(j,&cmd)==400);putn(j,"usd",25);
    putsj(j,"unknown","field");assert(decode_manual(j,&cmd)==400);json_object_object_del(j,"unknown");
    assert(decode_manual(j,&cmd)==200);json_object_put(j);
    cmd.received=cmd.quote=T;
    bool created=false;Json *result=NULL;
    assert(store_manual(hub.db,&cmd,true,&created,&result)==202&&created);json_object_put(result);
    assert(store_manual(hub.db,&cmd,false,&created,&result)==200&&!created);json_object_put(result);
    cmd.usd=26;assert(store_manual(hub.db,&cmd,true,&created,&result)==409&&!created);json_object_put(result);cmd.usd=25;
    ManualCommand other=cmd;snprintf(other.id,sizeof other.id,"manual-db-full-01");
    result=NULL;assert(store_manual(hub.db,&other,false,&created,&result)==503&&!created&&!result);
    Desk source=fresh();hub.manual=fresh();hub.manual.discretionary=true;
    manual_market(&source,T,100);manual_step(&hub.manual,&source);
    hub.manual_requests[0]=cmd;atomic_store(&hub.manual_in,1);pump_manual();
    assert(atomic_load(&hub.manual_out)==1&&hub.manual.pairs[0].pos.order&&!hub.manual.fills);
    save_manual_test();result=manual_lookup(hub.db,hub.run,cmd.id);
    assert(!strcmp(word(result,"status"),"queued"));json_object_put(result);
    manual_market(&source,T+300,100);manual_step(&hub.manual,&source);save_manual_test();
    result=manual_lookup(hub.db,hub.run,cmd.id);assert(!strcmp(word(result,"status"),"filled"));json_object_put(result);
    assert(store_manual(hub.db,&cmd,true,&created,&result)==200&&!created);json_object_put(result);
    assert(hub.manual.fills==1); // Retrying cannot submit another command.
    other=cmd;other.pair=1;other.received=other.quote=T+300;
    snprintf(other.id,sizeof other.id,"manual-db-cancel-entry");
    assert(store_manual(hub.db,&other,true,&created,&result)==202&&created);json_object_put(result);
    hub.manual_requests[1]=other;atomic_store(&hub.manual_in,2);pump_manual();
    other.action=MANUAL_CANCEL;other.usd=0;other.quote=0;snprintf(other.id,sizeof other.id,"manual-db-cancel-01");
    assert(store_manual(hub.db,&other,true,&created,&result)==202&&created);json_object_put(result);
    hub.manual_requests[2]=other;atomic_store(&hub.manual_in,3);pump_manual();save_manual_test();
    result=manual_lookup(hub.db,hub.run,"manual-db-cancel-entry");assert(!strcmp(word(result,"status"),"cancelled"));json_object_put(result);
    result=manual_lookup(hub.db,hub.run,other.id);assert(!strcmp(word(result,"status"),"cancelled"));json_object_put(result);
    // Old quotes and old commands both terminate without a fill.
    for(int k=0;k<2;k++){
        other=cmd;snprintf(other.id,sizeof other.id,"manual-db-expired-%d",k);
        other.quote=T-20000;other.received=k?T-6000:T+300;
        assert(store_manual(hub.db,&other,true,&created,&result)==202&&created);json_object_put(result);
        hub.manual_requests[3+k]=other;atomic_store(&hub.manual_in,4+k);pump_manual();save_manual_test();
        result=manual_lookup(hub.db,hub.run,other.id);assert(!strcmp(word(result,"status"),"rejected"));json_object_put(result);
    }
    assert(hub.manual.fills==1&&!hub.manual.pairs[1].pos.order);
    PGresult *rows=PQexec(hub.db,"SELECT count(*) FROM manual_journal WHERE detail->>'request_id'='manual-db-entry-01'");
    assert(PQresultStatus(rows)==PGRES_TUPLES_OK&&!strcmp(PQgetvalue(rows,0,0),"2"));PQclear(rows);
}
static void reject_without_waiting(Time start){
    Batch *b=calloc(1,sizeof *b);assert(b);
    for(int e=0;e<ENGINES;e++){b->successful[e]=true;b->checkpoint[e]=TRAIN_ROWS;}
    assert(failed_training(b));
    b->preview[0]=hub.outcome[0][0]; // Qualified BTC fixture from the prior test.
    assert(training_qualified(&b->preview[0],&hub.limits)&&!failed_training(b));
    b->preview[0]=(Study){0};b->successful[1]=false;
    assert(!failed_training(b)); // An unavailable provider is not a failed strategy.
    b->successful[1]=true;
    atomic_store(&hub.enabled[0],false);atomic_store(&hub.enabled[1],false);
    assert(!failed_training(b));
    atomic_store(&hub.enabled[0],true);atomic_store(&hub.enabled[1],true);
    restart(b);
    // New temporary run, same compatible frames, no fitting evidence.
    // Durable LLM plans from earlier fixtures replay without network requests.
    snprintf(hub.run,sizeof hub.run,"103");
    assert(command("DELETE FROM coordinator_windows WHERE symbol='PF_XBTUSD'",0,NULL));
    assert(command("UPDATE research_frames SET frame=jsonb_set(frame,'{eligible}','false') WHERE symbol='PF_XBTUSD'",0,NULL));
    assert(research_step(hub.db,0,b)&&b->count==900);
    assert(research_step(hub.db,0,b)&&b->count==3600);
    assert(research_step(hub.db,0,b)&&b->count==7200);
    assert(research_step(hub.db,0,b)&&!b->count);
    Time boundary=start+(TRAIN_ROWS-1)*1000LL;
    assert(b->cursor==boundary);
    for(int e=0;e<ENGINES;e++){
        const Study *out=&hub.outcome[e][0];
        assert(out->tested==boundary&&out->rows==TRAIN_ROWS&&!out->approved&&!out->validated);
        assert(strstr(out->reason,"next experiment"));
    }
    PGresult *r=PQexec(hub.db,"SELECT count(*),count(*) FILTER (WHERE (result->>'tested')::bigint>0) "
        "FROM coordinator_trials WHERE run=103 AND symbol='PF_XBTUSD'");
    assert(PQresultStatus(r)==PGRES_TUPLES_OK&&!strcmp(PQgetvalue(r,0,0),"8")&&!strcmp(PQgetvalue(r,0,1),"2"));PQclear(r);
    // A restart advances only past failed training, leaving the unused later
    // data available for the next experiment. Disable LLM before its new plan.
    restart(b);atomic_store(&hub.enabled[1],false);
    assert(research_step(hub.db,0,b)&&b->count==900&&b->frames[0].now==boundary+1000);
    assert(!hub.progress[0][0].tested&&!hub.progress[0][0].approved);
    atomic_store(&hub.enabled[1],true);
    restart(b);free(b);
}
static void populate_review(Time start,bool eligible){
    sample_history(0,1);Json *context=research_context(&hub.specs[0],&hub.limits);
    PGresult *r=PQexec(hub.db,"COPY research_frames(run,symbol,ms,frame) FROM STDIN");
    assert(PQresultStatus(r)==PGRES_COPY_IN);PQclear(r);
    for(int k=0;k<TEST_ROWS;k++){
        Frame f=history[k];f.now=start+1000*k;f.book.stamp=f.now-30;f.end=(f.now/HOUR+1)*HOUR;f.eligible=eligible;
        Json *doc=frame_json(&f);json_object_object_add(doc,"context",json_object_get(context));char *line=NULL;
        assert(asprintf(&line,"102\t%s\t%lld\t%s\n",symbols[0],(long long)f.now,
            json_object_to_json_string_ext(doc,JSON_C_TO_STRING_PLAIN))>0);
        assert(PQputCopyData(hub.db,line,(int)strlen(line))==1);free(line);json_object_put(doc);
    }
    assert(PQputCopyEnd(hub.db,NULL)==1);r=PQgetResult(hub.db);
    assert(r&&PQresultStatus(r)==PGRES_COMMAND_OK);PQclear(r);assert(!PQgetResult(hub.db));json_object_put(context);
}
static void review_database(void){
    ForwardReview r={0};Study initial=hub.active[0][0];assert(initial.approved);
    hub.active[0][0]=(Study){0};assert(forward_step(hub.db,0,0,&r));
    assert(hub.active[0][0].approved&&hub.active[0][0].tested==initial.tested&&!r.count);
    Desk d=fresh();reset(&hub.accounts[0],d.cfg,d.start);d.now=initial.tested+MODEL_TTL;
    data_pump(&d);assert(!using_model(hub.accounts[0].pairs,d.now)); // Recovery never resets TTL.
    d.now=initial.tested+100;data_pump(&d);assert(using_model(hub.accounts[0].pairs,d.now));
    Study trial=hub.outcome[0][0];hub.outcome[0][0]=(Study){.tested=initial.tested+1,.through=initial.tested+1,.updated=initial.updated+1};
    data_pump(&d);assert(hub.accounts[0].pairs[0].study.approved);hub.outcome[0][0]=trial;
    populate_review(initial.tested+1000,true);
    atomic_store(&hub.enabled[0],false);assert(forward_step(hub.db,0,0,&r)&&!r.count);
    assert(hub.active[0][0].tested==initial.tested);atomic_store(&hub.enabled[0],true);
    assert(forward_step(hub.db,0,0,&r));Study renewed=hub.active[0][0];
    assert(renewed.approved&&renewed.renewals==1&&renewed.tested==initial.tested+TEST_ROWS*1000LL);
    assert(!memcmp(&initial.model,&renewed.model,sizeof initial.model));
    assert(save_active(hub.db,0,0,r.context,&initial));assert(hub.active[0][0].tested==renewed.tested);
    assert(forward_step(hub.db,0,0,&r)&&hub.active[0][0].renewals==1); // No duplicate review.
    free(r.context);free(r.frames);r=(ForwardReview){0};hub.active[0][0]=(Study){0};
    assert(forward_step(hub.db,0,0,&r)&&hub.active[0][0].renewals==1);
    populate_review(renewed.tested+1000,false);assert(forward_step(hub.db,0,0,&r));
    assert(!hub.active[0][0].approved&&hub.active[0][0].renewals==2);
    Time failed=hub.active[0][0].tested;
    free(r.context);free(r.frames);r=(ForwardReview){0};hub.active[0][0]=(Study){0};
    assert(forward_step(hub.db,0,0,&r)&&!hub.active[0][0].approved&&hub.active[0][0].tested==failed);
    PGresult *q=PQexec(hub.db,"SELECT count(*) FROM model_reviews WHERE engine='deterministic' AND symbol='PF_XBTUSD'");
    assert(PQresultStatus(q)==PGRES_TUPLES_OK&&!strcmp(PQgetvalue(q,0,0),"3"));PQclear(q);
    hub.limits.fee_bp++;
    assert(forward_step(hub.db,0,0,&r)&&!hub.active[0][0].tested); // Different execution context cannot restore.
    hub.limits.fee_bp--;assert(forward_step(hub.db,0,0,&r)&&hub.active[0][0].tested==failed);
    free(r.context);free(r.frames);
}
static void qualification_cutover(Time start){
    assert(load_qualification(hub.db));Time activation=hub.validation_after;assert(activation>0);
    assert(load_qualification(hub.db)&&hub.validation_after==activation);
    hub.validation_after=start+(TRAIN_ROWS+100)*1000LL;
    assert(command("DELETE FROM coordinator_windows WHERE symbol='PF_ETHUSD'",0,NULL));
    Batch *b=calloc(1,sizeof *b);assert(b);
    for(int k=0;k<4;k++)assert(research_step(hub.db,1,b));
    assert(b->count==TRAIN_ROWS&&training_qualified(&b->preview[0],&hub.limits));
    assert(research_step(hub.db,1,b)&&b->count==BATCH_ROWS-101);
    assert(b->frames[TRAIN_ROWS].now==hub.validation_after+1000&&!b->preview[0].tested);
    Time through=b->cursor;restart(b);
    for(int k=0;k<5;k++)assert(research_step(hub.db,1,b));
    assert(b->count==BATCH_ROWS-101&&b->cursor==through&&b->frames[TRAIN_ROWS].now>hub.validation_after);
    restart(b);free(b);hub.validation_after=0;
}

int main(void){
    Desk d=fresh();
    Json *tool_schema=research_tools();
    Json *ids=field(field(field(json_object_array_get_idx(tool_schema,0),"parameters"),"properties"),"candidate_ids");
    assert(json_object_get_int(field(field(ids,"items"),"maximum"))==CANDIDATES-1);json_object_put(tool_schema);
    // No fitting labels means study_json omits training. Feedback and memory
    // compaction must still be safe and preserve the aggregate diagnostics.
    Json *empty_feedback=agent_feedback(&(Study){.reason="Collecting history"});
    assert(!field(empty_feedback,"training")&&field(empty_feedback,"search"));
    compact_training(empty_feedback);json_object_put(empty_feedback);
    hub.db=PQconnectdb("connect_timeout=5 options='-c statement_timeout=10000'");
    assert(PQstatus(hub.db)==CONNECTION_OK);
    char *schema=read_file("ledger.sql");assert(schema);
    const char *needle="CREATE TABLE IF NOT EXISTS",*replacement="CREATE TEMP TABLE IF NOT EXISTS";
    char *temporary=calloc(strlen(schema)*2+1,1);assert(temporary);
    const char *read=schema;char *write=temporary;const char *hit;
    while((hit=strstr(read,needle))){
        size_t n=(size_t)(hit-read);memcpy(write,read,n);write+=n;
        memcpy(write,replacement,strlen(replacement));write+=strlen(replacement);read=hit+strlen(needle);
    }
    strcpy(write,read);assert(command(temporary,0,NULL));free(temporary);free(schema);
    assert(command("INSERT INTO runs(id) OVERRIDING SYSTEM VALUE VALUES(101),(102),(103)",0,NULL));
    assert(load_control(hub.db));
    snprintf(hub.run,sizeof hub.run,"102");
    hub.limits=d.cfg;
    manual_database();
    for(int i=0;i<NPAIR;i++) hub.specs[i]=d.pairs[i].contract;
    Time start=utc_ms()-BATCH_ROWS*1000LL-60000;
    for(int i=0;i<NPAIR;i++) populate(i,start);
    // Seed LLM plans as explicit test fixtures. Recovery uses the production
    // planner replay path and must make zero external API calls.
    for(int i=0;i<NPAIR;i++){
        const int checkpoints[]={900,3600,7200,TRAIN_ROWS};
        for(int k=0;k<4;k++){
            bool selected[CANDIDATES];Json *memory=json_object_new_array();
            deterministic_plan(start,i,memory,selected);json_object_put(memory);
            Json *doc=json_object_new_object();putb(doc,"evaluated",true);
            json_object_object_add(doc,"selected_ids",plan_json(selected));
            Json *ctx=research_context(&hub.specs[i],&hub.limits);
            char first[32],through[32];snprintf(first,sizeof first,"%lld",(long long)start);
            snprintf(through,sizeof through,"%lld",(long long)(start+1000LL*(checkpoints[k]-1)));
            const char *args[]={symbols[i],first,through,json_object_to_json_string_ext(ctx,JSON_C_TO_STRING_PLAIN),
                json_object_to_json_string_ext(doc,JSON_C_TO_STRING_PLAIN)};
            PGresult *r=PQexecParams(hub.db,"INSERT INTO coordinator_trials(run,engine,symbol,first_ms,through_ms,revision,context,result) "
                "VALUES(101,'llm',$1,$2,$3,1,$4::jsonb,$5::jsonb)",5,NULL,args,NULL,NULL,0);
            assert(PQresultStatus(r)==PGRES_COMMAND_OK);PQclear(r);json_object_put(doc);json_object_put(ctx);
        }
    }
    // Same timestamp, incompatible assumptions, newer run: it must be ignored.
    assert(command("INSERT INTO research_frames SELECT 103,symbol,ms,"
        "jsonb_set(frame,'{context,tick}','0.02'::jsonb) FROM research_frames "
        "WHERE run=101 AND ms=(SELECT min(ms) FROM research_frames)",0,NULL));
    Batch *b=calloc(1,sizeof *b);
    assert(b);
    for(int i=0;i<NPAIR;i++){
        assert(research_step(hub.db,i,b)&&b->count==900);
        assert(research_step(hub.db,i,b)&&b->count==3600);
        Model frozen=b->preview[0].model;
        // Different limits cannot mix with the compatible unfinished batch.
        hub.limits.fee_bp++;
        assert(research_step(hub.db,i,b)&&!b->count);
        hub.limits.fee_bp--;
        restart(b);
        assert(research_step(hub.db,i,b)&&b->count==900);
        assert(research_step(hub.db,i,b)&&b->count==3600);
        assert(!memcmp(&frozen,&b->preview[0].model,sizeof frozen));
        assert(research_step(hub.db,i,b)&&b->count==7200);
        assert(research_step(hub.db,i,b)&&b->count==TRAIN_ROWS);
        assert(!hub.progress[0][i].tested&&!hub.progress[0][i].approved);
        assert(research_step(hub.db,i,b)&&!b->count);
        assert(hub.outcome[0][i].validated&&hub.outcome[0][i].approved==(i==0));
        Time consumed=hub.outcome[0][i].tested;
        restart(b);
        assert(research_step(hub.db,i,b)&&!b->count&&b->cursor==consumed);
        restart(b);
    }
    for(int e=0;e<ENGINES;e++) reset(&hub.accounts[e],d.cfg,start);
    d.now=start+(BATCH_ROWS-1)*1000LL+5000;
    data_pump(&d);
    assert(!using_model(d.pairs,d.now)&&!using_model(d.pairs+1,d.now));
    for(int e=0;e<ENGINES;e++){
        assert(using_model(hub.accounts[e].pairs,d.now)&&!using_model(hub.accounts[e].pairs+1,d.now));
        assert(hub.outcome[e][0].approved&&!hub.outcome[e][1].approved);
    }
    PGresult *r=PQexec(hub.db,"SELECT count(*) FROM coordinator_trials WHERE run=102");
    assert(PQresultStatus(r)==PGRES_TUPLES_OK&&!strcmp(PQgetvalue(r,0,0),"20"));
    PQclear(r);
    r=PQexec(hub.db,"SELECT count(*) FROM coordinator_trials WHERE run=102 AND "
        "jsonb_array_length(result->'candidate_audit')=(result->'search'->>'requested')::int "
        "AND (result->'search'->>'evaluated')::int+(result->'search'->>'insufficient_labels')::int="
        "(result->'search'->>'requested')::int");
    assert(PQresultStatus(r)==PGRES_TUPLES_OK&&!strcmp(PQgetvalue(r,0,0),"20"));PQclear(r);
    for(int e=0;e<ENGINES;e++)for(int i=0;i<NPAIR;i++){
        Json *detail=json_tokener_parse(hub.candidates[e][i]);
        assert(!strcmp(word(detail,"engine"),engines[e])&&!strcmp(word(detail,"symbol"),symbols[i]));
        assert(json_object_array_length(field(detail,"candidate_audit"))==SEARCH_BUDGET);
        json_object_put(detail);free(hub.candidates[e][i]);hub.candidates[e][i]=NULL;
    }
    r=PQexec(hub.db,"SELECT count(*) FROM agent_calls");
    assert(PQresultStatus(r)==PGRES_TUPLES_OK&&!strcmp(PQgetvalue(r,0,0),"0"));PQclear(r);
    review_database();
    qualification_cutover(start);
    reject_without_waiting(start);
    // An exhausted budget must fail before any network call, even with a key.
    Control limited=hub.control;limited.daily_calls=0;
    Json *request=json_object_new_object(),*audit=json_object_new_object();
    assert(!agent_request(hub.db,0,&limited,request,audit));json_object_put(request);json_object_put(audit);
    assert(strstr(hub.status[1][0],"budget"));
    PQfinish(hub.db);free(b);
    puts("Verified dual-engine recovery, context isolation, consumed holdouts, independent promotion and zero API calls during plan replay");
}
