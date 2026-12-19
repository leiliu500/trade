// Included by service.c; all secrets remain server-side.
static char *api_key(void){
    FILE *f=fopen("/run/meridian/openai.key","r");
    char key[1024]={0};
    if(f){size_t n=fread(key,1,sizeof key-1,f);fclose(f);key[n]=0;}
    else {const char *v=getenv("OPENAI_API_KEY");if(v) snprintf(key,sizeof key,"%s",v);}
    key[strcspn(key,"\r\n")]=0;
    return strdup(key);
}
static bool load_control(PGconn *db){
    PGresult *r=PQexec(db,"SELECT revision,deterministic_enabled,llm_enabled,model,"
        "input_usd_per_million,cached_usd_per_million,output_usd_per_million,max_calls_per_day "
        "FROM research_control WHERE id=1");
    bool ok=PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r)==1;
    if(ok){
        Control c={.revision=strtoll(PQgetvalue(r,0,0),NULL,10),
            .enabled={!strcmp(PQgetvalue(r,0,1),"t"),!strcmp(PQgetvalue(r,0,2),"t")},
            .input_price=strtod(PQgetvalue(r,0,4),NULL),.cached_price=strtod(PQgetvalue(r,0,5),NULL),
            .output_price=strtod(PQgetvalue(r,0,6),NULL),.daily_calls=atoi(PQgetvalue(r,0,7))};
        snprintf(c.model,sizeof c.model,"%s",PQgetvalue(r,0,3));
        pthread_mutex_lock(&hub.data);hub.control=c;pthread_mutex_unlock(&hub.data);
        for(int e=0;e<ENGINES;e++) atomic_store(&hub.enabled[e],c.enabled[e]);
        atomic_store(&hub.revision,c.revision);
    }
    PQclear(r);return ok;
}
static Json *control_json(void){
    pthread_mutex_lock(&hub.data);Control c=hub.control;pthread_mutex_unlock(&hub.data);
    Json *j=json_object_new_object();
    puti(j,"revision",c.revision);putb(j,"deterministic_enabled",c.enabled[0]);putb(j,"llm_enabled",c.enabled[1]);
    putsj(j,"model",c.model);putn(j,"input_usd_per_million",c.input_price);
    putn(j,"cached_usd_per_million",c.cached_price);putn(j,"output_usd_per_million",c.output_price);
    puti(j,"max_calls_per_day",c.daily_calls);puti(j,"candidate_budget",SEARCH_BUDGET);
    char *key=api_key();putb(j,"credential_configured",key&&*key);free(key);
    putb(j,"credential_rejected",atomic_load(&hub.credential_failed));
    return j;
}
static bool authorized(struct MHD_Connection *c){
    const char *expected=getenv("RESEARCH_CONTROL_TOKEN");
    const char *supplied=MHD_lookup_connection_value(c,MHD_HEADER_KIND,"Authorization");
    if(!expected||strlen(expected)<24||!supplied||strncmp(supplied,"Bearer ",7)) return false;
    supplied+=7;
    if(strlen(supplied)!=strlen(expected)) return false;
    unsigned diff=0;
    for(size_t i=0;i<strlen(expected);i++) diff|=(unsigned char)supplied[i]^(unsigned char)expected[i];
    return diff==0;
}
static bool write_key(const char *key){
    size_t n=strlen(key);
    if(n<20||n>900||strpbrk(key,"\r\n\t ")) return false;
    int fd=open("/run/meridian/openai.key.tmp",O_WRONLY|O_CREAT|O_TRUNC,0600);
    if(fd<0) return false;
    bool ok=write(fd,key,n)==(ssize_t)n&&fsync(fd)==0;
    close(fd);
    if(ok) ok=rename("/run/meridian/openai.key.tmp","/run/meridian/openai.key")==0;
    if(ok) atomic_store(&hub.credential_failed,false);
    return ok;
}
static unsigned update_control(Json *j){
    if(!json_object_is_type(j,json_type_object)||!json_object_object_length(j)) return 400;
    const char *allowed[]={"deterministic_enabled","llm_enabled","model","input_usd_per_million",
        "cached_usd_per_million","output_usd_per_million","max_calls_per_day","api_key"};
    json_object_object_foreach(j,k,v){
        bool found=false;for(size_t i=0;i<sizeof allowed/sizeof *allowed;i++) found|=!strcmp(k,allowed[i]);
        if(!found) return 400;
        if(!strcmp(k,"deterministic_enabled")||!strcmp(k,"llm_enabled")){
            if(!json_object_is_type(v,json_type_boolean)) return 400;
        }else if(!strcmp(k,"model")){
            const char *name=word(j,k);size_t n=strlen(name);
            if(!n||n>=96||strspn(name,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")!=n) return 400;
        }else if(!strcmp(k,"api_key")){
            const char *key=word(j,k);
            if(strlen(key)<20||strlen(key)>900||strpbrk(key,"\r\n\t ")) return 400;
        }else if(!strcmp(k,"max_calls_per_day")){
            if(!json_object_is_type(v,json_type_int)||json_object_get_int64(v)<1||json_object_get_int64(v)>200) return 400;
        }else if(!(scalar(j,k)>=0&&scalar(j,k)<=1000)) return 400;
    }
    PGconn *db=PQconnectdb("connect_timeout=3 options='-c statement_timeout=3000'");
    if(PQstatus(db)!=CONNECTION_OK){PQfinish(db);return 503;}
    // Strip credentials before any SQL, audit or response serialization.
    const char *key=word(j,"api_key");
    if(*key&&!write_key(key)){PQfinish(db);return 503;}
    bool credential_changed=*key!=0;
    json_object_object_del(j,"api_key");
    if(credential_changed) putb(j,"credential_updated",true);
    const char *args[]={json_object_to_json_string_ext(j,JSON_C_TO_STRING_PLAIN)};
    PGresult *r=PQexec(db,"BEGIN");bool ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);
    if(ok){
        r=PQexecParams(db,"UPDATE research_control SET revision=revision+1,updated=now(),"
            "deterministic_enabled=COALESCE(($1::jsonb->>'deterministic_enabled')::boolean,deterministic_enabled),"
            "llm_enabled=COALESCE(($1::jsonb->>'llm_enabled')::boolean,llm_enabled),"
            "model=COALESCE($1::jsonb->>'model',model),"
            "input_usd_per_million=COALESCE(($1::jsonb->>'input_usd_per_million')::float8,input_usd_per_million),"
            "cached_usd_per_million=COALESCE(($1::jsonb->>'cached_usd_per_million')::float8,cached_usd_per_million),"
            "output_usd_per_million=COALESCE(($1::jsonb->>'output_usd_per_million')::float8,output_usd_per_million),"
            "max_calls_per_day=COALESCE(($1::jsonb->>'max_calls_per_day')::int,max_calls_per_day) WHERE id=1",
            1,NULL,args,NULL,NULL,0);
        ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);
    }
    if(ok){r=PQexecParams(db,"INSERT INTO research_control_audit(change) VALUES($1::jsonb)",1,NULL,args,NULL,NULL,0);
        ok=PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);}
    r=PQexec(db,ok?"COMMIT":"ROLLBACK");ok=ok&&PQresultStatus(r)==PGRES_COMMAND_OK;PQclear(r);
    if(ok) ok=load_control(db);
    PQfinish(db);return ok?200:503;
}
typedef struct {size_t size;bool overflow;char body[4097];} ControlRequest;
static void request_done(void *cls,struct MHD_Connection *c,void **state,enum MHD_RequestTerminationCode code){
    (void)cls;(void)c;(void)code;free(*state);*state=NULL;
}
