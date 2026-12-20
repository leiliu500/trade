// A new qualification policy may reuse training history, but its test quotes
// must arrive after its durable activation time. Restarts never move the date.
static bool load_qualification(PGconn *db){
    char version[16];snprintf(version,sizeof version,"%d",QUALIFICATION_VERSION);
    const char *args[]={version};
    PGresult *r=PQexecParams(db,"INSERT INTO qualification_versions(version,activated_ms) "
        "VALUES($1,(extract(epoch FROM clock_timestamp())*1000)::bigint) "
        "ON CONFLICT(version) DO UPDATE SET version=excluded.version RETURNING activated_ms",
        1,NULL,args,NULL,NULL,0);
    bool ok=PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r)==1;
    if(ok)hub.validation_after=strtoll(PQgetvalue(r,0,0),NULL,10);
    PQclear(r);return ok;
}
// One statement commits the latest state and its append-only audit together.
// Repeated work after a crash cannot overwrite a newer review or resurrect a
// model whose forward evidence failed. A failed challenger never calls this.
static bool save_active(PGconn *db,int e,int i,const char *context,const Study *s){
    Json *doc=study_json(s);char stamp[32];snprintf(stamp,sizeof stamp,"%lld",(long long)s->tested);
    const char *args[]={engines[e],symbols[i],context,json_object_to_json_string_ext(doc,JSON_C_TO_STRING_PLAIN),hub.run,stamp};
    PGresult *r=PQexecParams(db,"WITH saved AS (INSERT INTO active_research_models(engine,symbol,context,state) "
        "VALUES($1,$2,$3::jsonb,$4::jsonb) ON CONFLICT(engine,symbol) DO UPDATE "
        "SET context=excluded.context,state=excluded.state WHERE active_research_models.context<>excluded.context "
        "OR (active_research_models.state->>'tested')::bigint<(excluded.state->>'tested')::bigint RETURNING state) "
        "INSERT INTO model_reviews(run,engine,symbol,tested_ms,context,state) "
        "SELECT $5,$1,$2,$6,$3::jsonb,state FROM saved ON CONFLICT DO NOTHING RETURNING state",
        6,NULL,args,NULL,NULL,0);
    bool ok=PQresultStatus(r)==PGRES_TUPLES_OK;
    if(ok&&PQntuples(r)){
        pthread_mutex_lock(&hub.data);hub.active[e][i]=*s;pthread_mutex_unlock(&hub.data);
    }
    PQclear(r);json_object_put(doc);return ok;
}
typedef struct {char *context;Frame *frames;int count;Time cursor,model_tested;} ForwardReview;
static bool forward_step(PGconn *db,int e,int i,ForwardReview *review){
    pthread_mutex_lock(&hub.data);Instrument contract=hub.specs[i];pthread_mutex_unlock(&hub.data);
    if(!contract.received)return true;
    Json *ctx=research_context(&contract,&hub.limits);char *context=encode(ctx);json_object_put(ctx);
    if(!context)return false;
    if(!review->context||strcmp(review->context,context)){
        const char *args[]={engines[e],symbols[i],context};
        PGresult *r=PQexecParams(db,"SELECT state FROM active_research_models WHERE engine=$1 AND symbol=$2 "
            "AND context=$3::jsonb",3,NULL,args,NULL,NULL,0);
        bool ok=PQresultStatus(r)==PGRES_TUPLES_OK;Study restored={0};
        if(ok&&PQntuples(r)){
            Json *doc=json_tokener_parse(PQgetvalue(r,0,0));
            // An incompatible policy is ignored; malformed current state fails
            // closed and is not silently replaced by an older approved row.
            if(json_object_get_int(field(doc,"qualification_version"))==QUALIFICATION_VERSION)
                ok=parse_study(doc,&contract,&restored);
            json_object_put(doc);
        }
        PQclear(r);
        if(!ok){free(context);return false;}
        free(review->context);review->context=context;context=NULL;
        review->count=0;review->cursor=review->model_tested=0;
        pthread_mutex_lock(&hub.data);hub.active[e][i]=restored;pthread_mutex_unlock(&hub.data);
    }
    free(context);
    pthread_mutex_lock(&hub.data);Study s=hub.active[e][i];pthread_mutex_unlock(&hub.data);
    if(s.tested!=review->model_tested){
        review->count=0;review->cursor=review->model_tested=s.tested;
    }
    if(!s.approved||!atomic_load(&hub.enabled[e]))return true;
    if(!review->frames)review->frames=calloc(TEST_ROWS,sizeof *review->frames);
    if(!review->frames)return false;
    char stamp[32],limit[16];snprintf(stamp,sizeof stamp,"%lld",(long long)review->cursor);
    snprintf(limit,sizeof limit,"%d",TEST_ROWS-review->count);
    const char *args[]={symbols[i],stamp,limit,review->context};
    PGresult *r=PQexecParams(db,"SELECT DISTINCT ON(ms) frame FROM research_frames WHERE symbol=$1 AND ms>$2 "
        "AND frame->'context'=$4::jsonb ORDER BY ms,run DESC LIMIT $3",4,NULL,args,NULL,NULL,0);
    bool ok=PQresultStatus(r)==PGRES_TUPLES_OK;int n=review->count;
    for(int k=0;ok&&k<PQntuples(r);k++){
        Json *doc=json_tokener_parse(PQgetvalue(r,k,0));
        ok=parse_frame(doc,review->frames+n)&&review->frames[n].now>(n?review->frames[n-1].now:review->cursor);
        json_object_put(doc);if(ok)n++;
    }
    PQclear(r);if(!ok)return false;
    if(n==TEST_ROWS){
        if(!renew_model(review->frames,n,hub.limits,&s))return false;
        s.updated=utc_ms();
        if(!save_active(db,e,i,review->context,&s))return false;
        review->count=0;review->cursor=review->model_tested=s.tested;
    }else{
        review->count=n;if(n)review->cursor=review->frames[n-1].now;
    }
    return true;
}
