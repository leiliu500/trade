#include "renewal.inc"
// Research and API I/O run off the market thread. The model receives training
// summaries and bounded numerical tools, never execution or promotion access.
typedef struct {
    Frame frames[BATCH_ROWS];
    int count,checkpoint[ENGINES];
    Time cursor;
    Instrument contract;
    Study preview[ENGINES];
    ResearchAudit audit[ENGINES];
    bool selected[ENGINES][CANDIDATES],successful[ENGINES];
    int64_t attempted_revision[ENGINES];
    char *context;
} Batch;
static void research_status(int e,int i,const char *message){
    pthread_mutex_lock(&hub.data);
    snprintf(hub.status[e][i],sizeof hub.status[e][i],"%s",message);
    pthread_mutex_unlock(&hub.data);
}
static Json *plan_json(const bool *selected){
    Json *a=json_object_new_array();
    for(int k=0;k<CANDIDATES;k++) if(selected[k]) json_object_array_add(a,json_object_new_int(k));
    return a;
}
static bool refresh_usage(PGconn *db){
    const char *args[]={hub.run};
    PGresult *r=PQexecParams(db,"SELECT count(*),COALESCE(sum(input_tokens),0),"
        "COALESCE(sum(cached_tokens),0),COALESCE(sum(output_tokens),0),"
        "COALESCE(sum(estimated_usd),0),count(*) FILTER(WHERE estimated_usd IS NULL) "
        "FROM agent_calls WHERE run=$1",1,NULL,args,NULL,NULL,0);
    bool ok=PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r)==1;
    if(ok){
        pthread_mutex_lock(&hub.data);
        hub.llm_calls=strtoll(PQgetvalue(r,0,0),NULL,10);
        hub.input_tokens=strtoll(PQgetvalue(r,0,1),NULL,10);
        hub.cached_tokens=strtoll(PQgetvalue(r,0,2),NULL,10);
        hub.output_tokens=strtoll(PQgetvalue(r,0,3),NULL,10);
        hub.estimated_spend=strtod(PQgetvalue(r,0,4),NULL);
        hub.unpriced_calls=strtoll(PQgetvalue(r,0,5),NULL,10);
        pthread_mutex_unlock(&hub.data);
    }
    PQclear(r);return ok;
}
typedef struct {char bytes[262145];size_t size;int64_t revision;} AgentResponse;
static size_t agent_write(char *buf,size_t size,size_t count,void *context){
    AgentResponse *b=context;
    if(!size||count>(sizeof b->bytes-1-b->size)/size) return 0;
    memcpy(b->bytes+b->size,buf,count*size);b->size+=count*size;
    b->bytes[b->size]=0;return count*size;
}
static int agent_cancel(void *context,curl_off_t a,curl_off_t b,curl_off_t c,curl_off_t d){
    (void)a;(void)b;(void)c;(void)d;
    AgentResponse *v=context;
    return atomic_load(&hub.stop_read)||!atomic_load(&hub.enabled[1])||
        atomic_load(&hub.revision)!=v->revision;
}
static Json *agent_request(PGconn *db,int i,const Control *cfg,Json *request,Json *audit){
    // Reserve a request durably before network I/O. Crashes cannot reset the
    // rolling 24-hour cap. There is exactly one research worker.
    char cap[16];snprintf(cap,sizeof cap,"%d",cfg->daily_calls);
    const char *args[]={hub.run,symbols[i],cfg->model,cap,
        json_object_to_json_string_ext(audit,JSON_C_TO_STRING_PLAIN)};
    PGresult *r=PQexecParams(db,"INSERT INTO agent_calls(run,symbol,model,status,detail) "
        "SELECT $1,$2,$3,'in_progress',$5::jsonb WHERE "
        "(SELECT count(*) FROM agent_calls WHERE at>now()-interval '24 hours')<$4::int RETURNING id",
        5,NULL,args,NULL,NULL,0);
    bool ok=PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r)==1;
    char id[32]={0};if(ok) snprintf(id,sizeof id,"%s",PQgetvalue(r,0,0));
    bool query_ok=PQresultStatus(r)==PGRES_TUPLES_OK;
    PQclear(r);
    if(!ok){research_status(1,i,query_ok?"Daily API request budget reached":"API ledger unavailable");return NULL;}
    char *key=api_key(),*authorization=NULL;
    if(key&&*key) (void)asprintf(&authorization,"Authorization: Bearer %s",key);
    free(key);
    CURL *curl=curl_easy_init();
    AgentResponse *body=calloc(1,sizeof *body);
    struct curl_slist *headers=NULL;
    headers=curl_slist_append(headers,"Content-Type: application/json");
    if(authorization) headers=curl_slist_append(headers,authorization);
    long http_code=0;CURLcode code=CURLE_FAILED_INIT;
    if(curl&&body&&authorization){
        body->revision=cfg->revision;
        curl_easy_setopt(curl,CURLOPT_URL,"https://api.openai.com/v1/responses");
        curl_easy_setopt(curl,CURLOPT_HTTPHEADER,headers);
        curl_easy_setopt(curl,CURLOPT_POSTFIELDS,json_object_to_json_string_ext(request,JSON_C_TO_STRING_PLAIN));
        curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,agent_write);
        curl_easy_setopt(curl,CURLOPT_WRITEDATA,body);
        curl_easy_setopt(curl,CURLOPT_NOSIGNAL,1L);
        curl_easy_setopt(curl,CURLOPT_CONNECTTIMEOUT,8L);
        curl_easy_setopt(curl,CURLOPT_TIMEOUT,35L);
        curl_easy_setopt(curl,CURLOPT_NOPROGRESS,0L);
        curl_easy_setopt(curl,CURLOPT_XFERINFOFUNCTION,agent_cancel);
        curl_easy_setopt(curl,CURLOPT_XFERINFODATA,body);
        code=curl_easy_perform(curl);
        curl_easy_getinfo(curl,CURLINFO_RESPONSE_CODE,&http_code);
    }
    if(curl) curl_easy_cleanup(curl);
    curl_slist_free_all(headers);free(authorization);
    Json *response=body?json_tokener_parse(body->bytes):NULL;free(body);
    Json *usage=field(response,"usage");
    bool priced=usage&&json_object_is_type(field(usage,"input_tokens"),json_type_int)&&
        json_object_is_type(field(usage,"output_tokens"),json_type_int);
    int64_t input=priced?json_object_get_int64(field(usage,"input_tokens")):0;
    int64_t output=priced?json_object_get_int64(field(usage,"output_tokens")):0;
    int64_t cached=priced?json_object_get_int64(field(field(usage,"input_tokens_details"),"cached_tokens")):0;
    if(input<0||output<0||cached<0||cached>input){priced=false;input=output=cached=0;}
    double dollars=((input-cached)*cfg->input_price+cached*cfg->cached_price+output*cfg->output_price)/1e6;
    char in[32],out[32],cache[32],price[48];
    snprintf(in,sizeof in,"%lld",(long long)input);snprintf(out,sizeof out,"%lld",(long long)output);
    snprintf(cache,sizeof cache,"%lld",(long long)cached);snprintf(price,sizeof price,"%.10f",dollars);
    ok=code==CURLE_OK&&http_code==200&&!strcmp(word(response,"status"),"completed");
    const char *status=ok?"completed":http_code==401?"authentication_failed":
        code==CURLE_ABORTED_BY_CALLBACK?"cancelled":http_code==429?"rate_limited":
        code!=CURLE_OK?"transport_error":"response_failed";
    if(http_code==401){atomic_store(&hub.credential_failed,true);priced=true;}
    puti(audit,"http_status",http_code);puti(audit,"revision",cfg->revision);
    putn(audit,"input_usd_per_million",cfg->input_price);putn(audit,"cached_usd_per_million",cfg->cached_price);
    putn(audit,"output_usd_per_million",cfg->output_price);
    // Only numeric usage and tool metadata are stored, never response text.
    const char *update[]={id,status,in,cache,out,priced?price:NULL,
        json_object_to_json_string_ext(audit,JSON_C_TO_STRING_PLAIN)};
    r=PQexecParams(db,"UPDATE agent_calls SET status=$2,input_tokens=$3,cached_tokens=$4,"
        "output_tokens=$5,estimated_usd=$6,detail=$7::jsonb WHERE id=$1",7,NULL,update,NULL,NULL,0);
    bool saved=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);
    saved=refresh_usage(db)&&saved;
    if(!ok||!saved){research_status(1,i,saved?status:"API result ledger unavailable");json_object_put(response);return NULL;}
    return response;
}
static Json *research_tools(void){
    return json_tokener_parse("[{\"type\":\"function\",\"name\":\"evaluate_candidates\","
        "\"description\":\"Evaluate candidate IDs on training data only; at most 48 distinct per checkpoint\","
        "\"strict\":true,\"parameters\":{\"type\":\"object\",\"properties\":{\"candidate_ids\":{"
        "\"type\":\"array\",\"items\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":455},"
        "\"minItems\":1,\"maxItems\":24}},\"required\":[\"candidate_ids\"],\"additionalProperties\":false}},"
        "{\"type\":\"function\",\"name\":\"finish_research\",\"description\":\"Finish after evaluating candidates\","
        "\"strict\":true,\"parameters\":{\"type\":\"object\",\"properties\":{},"
        "\"required\":[],\"additionalProperties\":false}}]");
}
static void compact_training(Json *doc){
    Json *training=field(doc,"training");
    if(json_object_is_type(training,json_type_object))json_object_object_del(training,"funnel");
}
static Json *agent_feedback(const Study *study){
    Json *score=study_json(study);
    // Detailed candidate audits stay local, including when no formula can fit.
    json_object_object_del(score,"horizons");compact_training(score);
    Json *groups=field(score,"families");
    for(size_t k=0;k<json_object_array_length(groups);k++)json_object_object_del(json_object_array_get_idx(groups,k),"funnel");
    Json *funnel=field(field(score,"search"),"funnel");
    if(json_object_is_type(funnel,json_type_object)){
        json_object_object_del(funnel,"cancellation_reasons");json_object_object_del(funnel,"rejection_reasons");
    }
    return score;
}
static bool agent_research(PGconn *db,int i,Batch *batch,int n,Json *memory,Study *out){
    char *key=api_key();bool has_key=key&&*key;free(key);
    if(!has_key||atomic_load(&hub.credential_failed)){
        research_status(1,i,has_key?"API credential rejected":"API credential missing");return false;
    }
    pthread_mutex_lock(&hub.data);Control cfg=hub.control;pthread_mutex_unlock(&hub.data);
    char *instructions=read_file("research/agent.md");
    if(!instructions){research_status(1,i,"Research instructions unavailable");return false;}
    Json *brief=training_brief(batch->frames,n);
    putsj(brief,"symbol",symbols[i]);json_object_object_add(brief,"prior_memory",json_object_get(memory));
    Json *input=json_object_new_string(json_object_to_json_string_ext(brief,JSON_C_TO_STRING_PLAIN));
    json_object_put(brief);
    bool *selected=batch->selected[1];memset(selected,0,CANDIDATES*sizeof *selected);
    char previous[256]={0};int count=0;bool ok=false;
    for(int turn=0;turn<3;turn++){
        if(!atomic_load(&hub.enabled[1])||atomic_load(&hub.revision)!=cfg.revision) break;
        research_status(1,i,"LLM selecting training experiments");
        Json *req=json_object_new_object();putsj(req,"model",cfg.model);putsj(req,"instructions",instructions);
        json_object_object_add(req,"input",input);input=NULL;
        json_object_object_add(req,"tools",research_tools());
        putsj(req,"tool_choice","required");putb(req,"parallel_tool_calls",false);putb(req,"store",true);
        puti(req,"max_output_tokens",1500);
        if(!strncmp(cfg.model,"gpt-6",5)||!strncmp(cfg.model,"gpt-5.4",7)){
            Json *reasoning=json_object_new_object();putsj(reasoning,"effort","none");
            json_object_object_add(req,"reasoning",reasoning);
        }
        if(*previous) putsj(req,"previous_response_id",previous);
        Json *audit=json_object_new_object();puti(audit,"first_ms",batch->frames[0].now);
        puti(audit,"training_through_ms",batch->frames[n-1].now);puti(audit,"turn",turn+1);
        json_object_object_add(audit,"selected_before",plan_json(selected));
        Json *response=agent_request(db,i,&cfg,req,audit);
        json_object_put(req);json_object_put(audit);
        if(!response) break;
        Json *items=field(response,"output"),*call=NULL;int calls=0;
        for(size_t k=0;json_object_is_type(items,json_type_array)&&k<json_object_array_length(items);k++){
            Json *item=json_object_array_get_idx(items,k);
            if(!strcmp(word(item,"type"),"function_call")){call=item;calls++;}
        }
        bool finish=call&&!strcmp(word(call,"name"),"finish_research");
        Json *params=call?json_tokener_parse(word(call,"arguments")):NULL;
        bool valid=calls==1&&*word(call,"call_id")&&json_object_is_type(params,json_type_object);
        if(finish) valid=valid&&count>0&&json_object_object_length(params)==0;
        else valid=valid&&call&&!strcmp(word(call,"name"),"evaluate_candidates")&&
            json_object_object_length(params)==1&&extend_plan(field(params,"candidate_ids"),selected,&count);
        json_object_put(params);
        if(!valid){research_status(1,i,"Invalid research tool response");json_object_put(response);break;}
        if(finish){ok=true;json_object_put(response);break;}
        research_status(1,i,"Evaluating LLM experiments");
        research_diagnosed(batch->frames,n,&batch->contract,hub.limits,selected,out,&batch->audit[1]);
        if(turn==2||count==SEARCH_BUDGET){ok=true;json_object_put(response);break;}
        snprintf(previous,sizeof previous,"%s",word(response,"id"));
        if(!*previous){research_status(1,i,"Missing API response ID");json_object_put(response);break;}
        input=json_object_new_array();Json *result=json_object_new_object(),*score=agent_feedback(out);
        puti(score,"unique_candidates_requested",count);puti(score,"remaining_budget",SEARCH_BUDGET-count);
        putsj(result,"type","function_call_output");putsj(result,"call_id",word(call,"call_id"));
        putsj(result,"output",json_object_to_json_string_ext(score,JSON_C_TO_STRING_PLAIN));
        json_object_array_add(input,result);json_object_put(score);json_object_put(response);
    }
    json_object_put(input);free(instructions);
    return ok&&atomic_load(&hub.enabled[1])&&atomic_load(&hub.revision)==cfg.revision;
}
static Json *memory_for(PGconn *db,int e,int i,const Batch *b){
    char first[32];snprintf(first,sizeof first,"%lld",(long long)b->frames[0].now);
    const char *args[]={engines[e],symbols[i],first,b->context};
    PGresult *r=PQexecParams(db,"SELECT result FROM coordinator_trials WHERE engine=$1 AND symbol=$2 "
        "AND through_ms<$3::bigint AND context=$4::jsonb AND result->>'evaluated'='true' "
        "ORDER BY through_ms DESC,id DESC LIMIT 16",4,NULL,args,NULL,NULL,0);
    Json *a=PQresultStatus(r)==PGRES_TUPLES_OK?json_object_new_array():NULL;
    for(int k=0;a&&k<PQntuples(r);k++){
        Json *v=json_tokener_parse(PQgetvalue(r,k,0));
        // Compact structured memory: no opaque model output or hidden state.
        Json *m=json_object_new_object();const char *keys[]={"candidate_id","training","reason","tested","approved"};
        for(size_t j=0;j<sizeof keys/sizeof *keys;j++)
            if(field(v,keys[j])) json_object_object_add(m,keys[j],json_object_get(field(v,keys[j])));
        compact_training(m);
        json_object_array_add(a,m);json_object_put(v);
    }
    PQclear(r);return a;
}
static bool record_trial(PGconn *db,int e,int i,const Batch *b,Study *s,bool evaluated){
    char first[32],through[32],rev[32];
    snprintf(first,sizeof first,"%lld",(long long)b->frames[0].now);
    snprintf(through,sizeof through,"%lld",(long long)s->through);
    snprintf(rev,sizeof rev,"%lld",(long long)b->attempted_revision[e]);
    Json *doc=study_json(s);putb(doc,"evaluated",evaluated);
    putsj(doc,"engine",engines[e]);putsj(doc,"symbol",symbols[i]);puti(doc,"run",strtoll(hub.run,NULL,10));
    puti(doc,"first_ms",b->frames[0].now);
    json_object_object_add(doc,"candidate_audit",research_audit_json(&b->audit[e]));
    json_object_object_add(doc,"selected_ids",plan_json(b->selected[e]));
    const char *args[]={hub.run,engines[e],symbols[i],first,through,rev,b->context,
        json_object_to_json_string_ext(doc,JSON_C_TO_STRING_PLAIN)};
    PGresult *r=PQexecParams(db,"INSERT INTO coordinator_trials(run,engine,symbol,first_ms,through_ms,revision,context,result) "
        "VALUES($1,$2,$3,$4,$5,$6,$7::jsonb,$8::jsonb) "
        "ON CONFLICT(run,engine,symbol,through_ms,revision) DO UPDATE SET result=excluded.result "
        "WHERE COALESCE((coordinator_trials.result->>'tested')::bigint,0)=0 "
        "AND COALESCE((excluded.result->>'tested')::bigint,0)>0",8,NULL,args,NULL,NULL,0);
    bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);
    if(ok){
        char *detail=encode(doc);
        pthread_mutex_lock(&hub.screen);free(hub.candidates[e][i]);hub.candidates[e][i]=detail;pthread_mutex_unlock(&hub.screen);
    }
    json_object_put(doc);return ok;
}
// Rebuild coefficients from a durable plan after a restart without buying the
// same LLM decision again. No future data enters this replay.
static int restore_plan(PGconn *db,int e,int i,Batch *b,int n){
    char first[32],through[32];snprintf(first,sizeof first,"%lld",(long long)b->frames[0].now);
    snprintf(through,sizeof through,"%lld",(long long)b->frames[n-1].now);
    const char *args[]={engines[e],symbols[i],first,through,b->context};
    PGresult *r=PQexecParams(db,"SELECT result->'selected_ids' FROM coordinator_trials WHERE engine=$1 AND symbol=$2 "
        "AND first_ms=$3 AND through_ms=$4 AND context=$5::jsonb AND result->>'evaluated'='true' "
        "ORDER BY id DESC LIMIT 1",5,NULL,args,NULL,NULL,0);
    int found=PQresultStatus(r)==PGRES_TUPLES_OK?PQntuples(r):-1;
    if(found==1){
        Json *ids=json_tokener_parse(PQgetvalue(r,0,0));
        memset(b->selected[e],0,sizeof b->selected[e]);
        size_t count=json_object_is_type(ids,json_type_array)?json_object_array_length(ids):0;
        if(!count||count>SEARCH_BUDGET) found=-1;
        for(size_t k=0;found==1&&k<count;k++){
            Json *v=json_object_array_get_idx(ids,k);int id=json_object_get_int(v);
            if(!json_object_is_type(v,json_type_int)||id<0||id>=CANDIDATES||b->selected[e][id]) found=-1;
            else b->selected[e][id]=true;
        }
        json_object_put(ids);
    }
    PQclear(r);return found;
}
static bool failed_training(const Batch *b){
    bool active=false,known=true,qualified=false;
    for(int e=0;e<ENGINES;e++)if(atomic_load(&hub.enabled[e])){
        active=true;known&=b->successful[e]&&b->checkpoint[e]==TRAIN_ROWS;
        qualified|=training_qualified(&b->preview[e],&hub.limits);
    }
    return active&&known&&!qualified;
}
static bool research_step(PGconn *db,int i,Batch *b){
    pthread_mutex_lock(&hub.data);Instrument contract=hub.specs[i];pthread_mutex_unlock(&hub.data);
    if(!contract.received) return true;
    Json *ctx=research_context(&contract,&hub.limits);char *context=encode(ctx);json_object_put(ctx);
    if(!context) return false;
    if(!b->context||strcmp(b->context,context)){
        const char *args[]={symbols[i],context};
        PGresult *r=PQexecParams(db,"SELECT GREATEST(COALESCE(max(through_ms),0),"
            "(extract(epoch FROM now()-interval '7 days')*1000)::bigint) FROM coordinator_windows "
            "WHERE symbol=$1 AND context=$2::jsonb",2,NULL,args,NULL,NULL,0);
        bool ok=PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r)==1;
        if(ok){
            Time cursor=strtoll(PQgetvalue(r,0,0),NULL,10);free(b->context);
            memset(b,0,sizeof *b);b->cursor=cursor;b->context=context;context=NULL;b->contract=contract;
        }
        PQclear(r);if(!ok){free(context);return false;}
    }
    free(context);
    int n=b->count,next=n<900?900:n<3600?3600:n<7200?7200:n<TRAIN_ROWS?TRAIN_ROWS:BATCH_ROWS;
    char stamp[32],limit[16];snprintf(stamp,sizeof stamp,"%lld",(long long)(n>=TRAIN_ROWS&&b->cursor<hub.validation_after?hub.validation_after:b->cursor));
    snprintf(limit,sizeof limit,"%d",next-n);
    const char *args[]={symbols[i],stamp,limit,b->context};
    PGresult *q=PQexecParams(db,"SELECT DISTINCT ON(ms) frame FROM research_frames WHERE symbol=$1 AND ms>$2 "
        "AND frame->'context'=$4::jsonb ORDER BY ms,run DESC LIMIT $3",4,NULL,args,NULL,NULL,0);
    bool ok=PQresultStatus(q)==PGRES_TUPLES_OK;
    for(int k=0;ok&&k<PQntuples(q);k++){
        Json *j=json_tokener_parse(PQgetvalue(q,k,0));Frame *row=&b->frames[n];
        ok=parse_frame(j,row)&&row->now>(n?b->frames[n-1].now:b->cursor);json_object_put(j);if(ok)n++;
    }
    PQclear(q);if(!ok) return false;
    int checkpoint=n>=TRAIN_ROWS?TRAIN_ROWS:n>=7200?7200:n>=3600?3600:n>=900?900:0;
    for(int e=0;e<ENGINES;e++){
        bool enabled=atomic_load(&hub.enabled[e]);int64_t revision=atomic_load(&hub.revision);
        if(!enabled) research_status(e,i,"Disabled; positions still managed");
        bool attempt=checkpoint&&enabled&&(b->checkpoint[e]!=checkpoint||
            (!b->successful[e]&&b->attempted_revision[e]!=revision));
        if(attempt){
            b->attempted_revision[e]=revision;b->checkpoint[e]=checkpoint;b->successful[e]=false;
            memset(&b->audit[e],0,sizeof b->audit[e]);
            Study s={0};int restored=restore_plan(db,e,i,b,checkpoint);if(restored<0)return false;
            if(restored){
                research_status(e,i,"Replaying persisted experiment plan");
                research_diagnosed(b->frames,checkpoint,&b->contract,hub.limits,b->selected[e],&s,&b->audit[e]);
                b->successful[e]=true;
            }else{
                Json *memory=memory_for(db,e,i,b);if(!memory)return false;
                if(!e){
                    research_status(e,i,"Evaluating deterministic experiments");
                    deterministic_plan(b->frames[0].now,i,memory,b->selected[e]);
                    research_diagnosed(b->frames,checkpoint,&b->contract,hub.limits,b->selected[e],&s,&b->audit[e]);
                    b->successful[e]=true;
                }else b->successful[e]=agent_research(db,i,b,checkpoint,memory,&s);
                json_object_put(memory);
            }
            if(!b->successful[e]){s.approved=false;s.reason="Research unavailable; no candidate frozen";}
            s.rows=checkpoint;s.through=b->frames[checkpoint-1].now;s.updated=utc_ms();
            b->preview[e]=s;
            if(!record_trial(db,e,i,b,&s,b->successful[e])){b->checkpoint[e]=0;return false;}
        }
        Study s=b->preview[e];s.rows=n;if(n)s.through=b->frames[n-1].now;s.updated=utc_ms();
        if(n==BATCH_ROWS){
            if(b->successful[e]&&b->checkpoint[e]==TRAIN_ROWS&&enabled){
                validate_model(b->frames,&b->contract,hub.limits,&s);
            }else{
                s.approved=false;s.tested=s.through;s.reason="Not evaluated: research disabled or unavailable";
            }
            if(!record_trial(db,e,i,b,&s,b->successful[e]&&enabled))return false;
            if(s.approved&&!save_active(db,e,i,b->context,&s))return false;
        }
        if(enabled&&b->successful[e]) research_status(e,i,s.reason?s.reason:"Collecting history");
        else if(enabled&&!checkpoint) research_status(e,i,"Collecting training history");
        pthread_mutex_lock(&hub.data);hub.progress[e][i]=s;
        if(s.tested)hub.outcome[e][i]=s;
        pthread_mutex_unlock(&hub.data);
        b->preview[e]=s;
    }
    bool finished=n==BATCH_ROWS;
    if(n==TRAIN_ROWS){
        // A failed training winner can never reach validation. Do not reserve
        // four further hours of market data for an impossible promotion.
        // If either active engine qualifies, both retain the original shared
        // two unseen folds. Provider failures are retriable, not negative data.
        if(failed_training(b)){
            for(int e=0;e<ENGINES;e++){
                bool enabled=atomic_load(&hub.enabled[e]);Study s=b->preview[e];
                s.approved=s.validated=false;s.tested=s.through;s.updated=utc_ms();
                s.reason=enabled?"Training failed; next experiment starts immediately":
                    "Not evaluated: research disabled";
                if(!record_trial(db,e,i,b,&s,enabled&&b->successful[e]))return false;
                pthread_mutex_lock(&hub.data);hub.progress[e][i]=hub.outcome[e][i]=s;pthread_mutex_unlock(&hub.data);
                research_status(e,i,s.reason);
            }
            finished=true;
        }
    }
    if(n)b->cursor=b->frames[n-1].now;
    if(finished){
        snprintf(stamp,sizeof stamp,"%lld",(long long)b->cursor);
        const char *consume[]={symbols[i],stamp,b->context};
        q=PQexecParams(db,"INSERT INTO coordinator_windows VALUES($1,$2,$3::jsonb) ON CONFLICT DO NOTHING",
            3,NULL,consume,NULL,NULL,0);ok=PQresultStatus(q)==PGRES_COMMAND_OK;PQclear(q);
        if(!ok)return false;
        memset(b->preview,0,sizeof b->preview);memset(b->checkpoint,0,sizeof b->checkpoint);
        memset(b->successful,0,sizeof b->successful);memset(b->selected,0,sizeof b->selected);
    }
    b->count=finished?0:n;return true;
}
static void *research_loop(void *ignored){
    (void)ignored;Batch *batch=calloc(NPAIR,sizeof *batch);PGconn *db=NULL;
    ForwardReview reviews[ENGINES][NPAIR]={0};
    if(!batch){atomic_store(&hub.failed,true);return NULL;}
    while(!atomic_load(&hub.stop_read)&&!data_failed()){
        if(!db)db=PQconnectdb("connect_timeout=4 tcp_user_timeout=5000 options='-c statement_timeout=10000'");
        bool ok=PQstatus(db)==CONNECTION_OK;
        for(int i=0;i<NPAIR&&ok&&!atomic_load(&hub.stop_read);i++){
            for(int e=0;e<ENGINES&&ok;e++)ok=forward_step(db,e,i,&reviews[e][i]);
            if(ok)ok=research_step(db,i,batch+i);
        }
        if(!ok){
            for(int e=0;e<ENGINES;e++)for(int i=0;i<NPAIR;i++)research_status(e,i,"Research database unavailable; retrying");
            PQfinish(db);db=NULL;
        }
        for(int k=0;k<150&&!atomic_load(&hub.stop_read);k++)pause_ms(100);
    }
    if(db)PQfinish(db);
    for(int i=0;i<NPAIR;i++)free(batch[i].context);
    for(int e=0;e<ENGINES;e++)for(int i=0;i<NPAIR;i++){
        free(reviews[e][i].context);free(reviews[e][i].frames);
    }
    free(batch);return NULL;
}
