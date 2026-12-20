// HTTP is the sole command producer; the market loop alone mutates the account.
// Commands are committed before enqueueing. A restart abandons pending commands.
static bool manual_id(const char *id){
    size_t n=strlen(id);
    return n>=16&&n<=64&&strspn(id,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")==n;
}
static unsigned manual_error(char **out,unsigned status,const char *reason){
    Json *j=json_object_new_object();putsj(j,"error",reason);*out=encode(j);json_object_put(j);return status;
}
static unsigned decode_manual(Json *j,ManualCommand *cmd){
    if(!json_object_is_type(j,json_type_object))return 400;
    const char *allowed[]={"run","request_id","symbol","action","usd","quote_ms"};
    json_object_object_foreach(j,k,v){
        (void)v;bool found=false;
        for(size_t n=0;n<sizeof allowed/sizeof *allowed;n++)found|=!strcmp(k,allowed[n]);
        if(!found)return 400;
    }
    if(!json_object_is_type(field(j,"run"),json_type_int))return 400;
    if(json_object_get_int64(field(j,"run"))!=strtoll(hub.run,NULL,10))return 409;
    if(!manual_id(word(j,"request_id")))return 400;
    *cmd=(ManualCommand){.pair=-1,.action=-1,.received=utc_ms()};
    for(int i=0;i<NPAIR;i++)if(!strcmp(word(j,"symbol"),symbols[i]))cmd->pair=i;
    for(int a=0;a<4;a++)if(!strcmp(word(j,"action"),manual_actions[a]))cmd->action=a;
    if(cmd->pair<0||cmd->action<0)return 400;
    snprintf(cmd->id,sizeof cmd->id,"%s",word(j,"request_id"));
    if(cmd->action<MANUAL_CLOSE){
        cmd->usd=scalar(j,"usd");
        if(!isfinite(cmd->usd)||cmd->usd<=0||cmd->usd>hub.limits.max_trade||
           !json_object_is_type(field(j,"quote_ms"),json_type_int))return 400;
        cmd->quote=json_object_get_int64(field(j,"quote_ms"));if(cmd->quote<=0)return 400;
    }else if(field(j,"usd")||field(j,"quote_ms"))return 400;
    return 200;
}
static Json *manual_lookup(PGconn *db,const char *run,const char *id){
    const char *args[]={run,id};
    PGresult *r=PQexecParams(db,"SELECT row_to_json(c) FROM manual_commands c WHERE run=$1 AND request_id=$2",
        2,NULL,args,NULL,NULL,0);
    Json *j=PQresultStatus(r)==PGRES_TUPLES_OK&&PQntuples(r)==1?json_tokener_parse(PQgetvalue(r,0,0)):NULL;
    PQclear(r);return j;
}
static unsigned store_manual(PGconn *db,const ManualCommand *cmd,bool space,bool *created,Json **result){
    char amount[48],quote[32],received[32];
    snprintf(amount,sizeof amount,"%.17g",cmd->usd);snprintf(quote,sizeof quote,"%lld",(long long)cmd->quote);
    snprintf(received,sizeof received,"%lld",(long long)cmd->received);
    const char *args[]={hub.run,cmd->id,symbols[cmd->pair],manual_actions[cmd->action],amount,quote,received,space?"true":"false"};
    PGresult *r=PQexecParams(db,"INSERT INTO manual_commands(run,request_id,symbol,action,usd,quote_ms,received_ms) "
        "SELECT $1,$2,$3,$4,$5,$6,$7 WHERE $8::boolean ON CONFLICT DO NOTHING RETURNING row_to_json(manual_commands)",
        8,NULL,args,NULL,NULL,0);
    bool ok=PQresultStatus(r)==PGRES_TUPLES_OK;*created=ok&&PQntuples(r)==1;
    *result=*created?json_tokener_parse(PQgetvalue(r,0,0)):NULL;PQclear(r);
    if(!ok)return 503;
    if(!*created)*result=manual_lookup(db,hub.run,cmd->id);
    if(!*result)return 503;
    if(strcmp(word(*result,"symbol"),symbols[cmd->pair])||strcmp(word(*result,"action"),manual_actions[cmd->action])||
       scalar(*result,"usd")!=cmd->usd||json_object_get_int64(field(*result,"quote_ms"))!=cmd->quote)return 409;
    putb(*result,"duplicate",!*created);return *created?202:200;
}
static unsigned accept_manual(Json *j,char **out){
    ManualCommand cmd;unsigned status=decode_manual(j,&cmd);
    if(status!=200)return manual_error(out,status,status==409?"Paper run changed; refresh before trading":"Invalid manual order");
    if(data_failed()||atomic_load(&hub.stop_read))return manual_error(out,503,"Paper desk unavailable");
    unsigned head=atomic_load(&hub.manual_in);
    bool space=head-atomic_load(&hub.manual_out)<MANUAL_QUEUE;
    PGconn *db=PQconnectdb("connect_timeout=3 options='-c statement_timeout=3000'");
    if(PQstatus(db)!=CONNECTION_OK){PQfinish(db);return manual_error(out,503,"Command ledger unavailable");}
    bool created=false;Json *result=NULL;
    status=store_manual(db,&cmd,space,&created,&result);PQfinish(db);
    if(status==200||status==202){
        if(created){hub.manual_requests[head%MANUAL_QUEUE]=cmd;atomic_store(&hub.manual_in,head+1);}
        *out=encode(result);
    }else manual_error(out,status,status==409?"Request ID already belongs to a different order":"Command queue or ledger unavailable");
    json_object_put(result);return status;
}
static void pump_manual(void){
    unsigned tail=atomic_load(&hub.manual_out);
    while(tail!=atomic_load(&hub.manual_in)&&
          hub.manual_receipt_sequence-atomic_load(&hub.manual_receipt_saved)<MANUAL_QUEUE){
        ManualCommand cmd=hub.manual_requests[tail%MANUAL_QUEUE];
        if(hub.manual.now<cmd.received)break;
        const char *reason=NULL;
        if(hub.manual.now-cmd.received>5000)reason="Manual command expired before execution";
        else if(cmd.action<MANUAL_CLOSE&&(hub.manual.now-cmd.quote>10000||cmd.quote>hub.manual.now+1000))
            reason="Cost preview expired; review a fresh quote";
        else reason=manual_order(&hub.manual,cmd.pair,cmd.action,cmd.usd,cmd.id);
        uint64_t n=++hub.manual_receipt_sequence;
        hub.manual_receipts[(n-1)%MANUAL_QUEUE]=(ManualReceipt){.command=cmd,.sequence=n,.processed=hub.manual.now,
            .status=reason?"rejected":cmd.action==MANUAL_CANCEL?"cancelled":"queued",
            .reason=reason?reason:cmd.action==MANUAL_CANCEL?"Pending manual entry cancelled":"Manual order queued; fill not guaranteed"};
        atomic_store(&hub.manual_out,++tail);
    }
}
static bool persist_manual(const Snapshot *snapshot,Json *account,const char *stamp){
    if(snapshot->manual.seq-hub.manual_saved>AUDIT)return false;
    uint64_t first=atomic_load(&hub.manual_receipt_saved);
    if(snapshot->receipt_sequence-first>MANUAL_QUEUE)return false;
    const char *args[]={hub.run,stamp,json_object_to_json_string_ext(account,JSON_C_TO_STRING_PLAIN)};
    bool ok=command("INSERT INTO manual_accounts VALUES($1,$2,$3::jsonb) ON CONFLICT(run) "
        "DO UPDATE SET ms=excluded.ms,state=excluded.state",3,args);
    for(uint64_t k=first;ok&&k<snapshot->receipt_sequence;k++){
        const ManualReceipt *r=&snapshot->receipts[k%MANUAL_QUEUE];if(r->sequence!=k+1)return false;
        char processed[32];snprintf(processed,sizeof processed,"%lld",(long long)r->processed);
        const char *receipt[]={hub.run,r->command.id,processed,r->status,r->reason};
        ok=command("UPDATE manual_commands SET processed_ms=$3,status=$4,reason=$5 "
            "WHERE run=$1 AND request_id=$2 AND status='received'",5,receipt);
    }
    char cursor[32];snprintf(cursor,sizeof cursor,"%llu",(unsigned long long)hub.manual_saved);
    const char *events[]={hub.run,cursor,json_object_to_json_string_ext(field(account,"events"),JSON_C_TO_STRING_PLAIN)};
    if(ok)ok=command("INSERT INTO manual_journal SELECT $1,(v->>'seq')::bigint,(v->>'at')::bigint,v "
        "FROM jsonb_array_elements($3::jsonb) v WHERE (v->>'seq')::bigint>$2::bigint",3,events);
    // Latest event per request: keep partial exit fills explicit, never claim a
    // full close merely because one reduction filled.
    if(ok)ok=command("UPDATE manual_commands c SET status=e.status,reason=e.reason,processed_ms=e.ms FROM "
        "(SELECT DISTINCT ON(v->>'request_id') v->>'request_id' AS id,(v->>'at')::bigint AS ms,v->>'note' AS reason,"
        "CASE WHEN v->>'kind' IN('Open long','Open short') THEN 'filled' "
        "WHEN v->>'kind' IN('Close long','Close short') THEN 'exit_fill' "
        "WHEN v->>'kind'='Cancelled' THEN 'cancelled' ELSE 'rejected' END AS status "
        "FROM jsonb_array_elements($3::jsonb) v WHERE (v->>'seq')::bigint>$2::bigint AND v ? 'request_id' "
        "AND v->>'kind' IN('Open long','Open short','Close long','Close short','Cancelled','Rejected') "
        "ORDER BY v->>'request_id',(v->>'seq')::bigint DESC) e WHERE c.run=$1 AND c.request_id=e.id",3,events);
    // A committed request whose HTTP connection failed before enqueueing must
    // become terminal. The market loop never executes commands older than 5s.
    const char *expiry[]={hub.run,stamp};
    if(ok)ok=command("UPDATE manual_commands SET status='expired',processed_ms=$2,reason='Command was not executed before expiry' "
        "WHERE run=$1 AND status='received' AND received_ms<$2::bigint-10000",2,expiry);
    return ok;
}
static unsigned manual_status_http(struct MHD_Connection *c,char **out){
    const char *id=MHD_lookup_connection_value(c,MHD_GET_ARGUMENT_KIND,"request_id");
    const char *run=MHD_lookup_connection_value(c,MHD_GET_ARGUMENT_KIND,"run");
    if(!id||!manual_id(id)||!run||!*run||strlen(run)>18||strspn(run,"0123456789")!=strlen(run))
        return manual_error(out,400,"Valid run and request ID required");
    PGconn *db=PQconnectdb("connect_timeout=3 options='-c statement_timeout=3000'");
    if(PQstatus(db)!=CONNECTION_OK){PQfinish(db);return manual_error(out,503,"Command ledger unavailable");}
    Json *result=manual_lookup(db,run,id);PQfinish(db);
    if(!result)return manual_error(out,404,"Manual request not found");
    *out=encode(result);json_object_put(result);return 200;
}
static unsigned manual_quote_http(struct MHD_Connection *c,char **out){
    const char *symbol=MHD_lookup_connection_value(c,MHD_GET_ARGUMENT_KIND,"symbol");
    const char *side=MHD_lookup_connection_value(c,MHD_GET_ARGUMENT_KIND,"side");
    const char *amount=MHD_lookup_connection_value(c,MHD_GET_ARGUMENT_KIND,"usd");
    int i=-1,sign=side&&!strcmp(side,"buy")?1:side&&!strcmp(side,"sell")?-1:0;
    for(int k=0;symbol&&k<NPAIR;k++)if(!strcmp(symbol,symbols[k]))i=k;
    char *end=NULL;double usd=amount?strtod(amount,&end):NAN;
    if(i<0||!sign||!amount||!end||*end||!isfinite(usd)||usd<=0||usd>hub.limits.max_trade)
        return manual_error(out,400,"Valid symbol, side and bounded USD size required");
    pthread_mutex_lock(&hub.screen);Desk d=hub.manual_screen;pthread_mutex_unlock(&hub.screen);
    d.now=utc_ms();Pair *p=&d.pairs[i];ManualQuote quote;
    if(d.halted||d.incomplete)return manual_error(out,409,"Manual account risk halt");
    if(p->pos.units||p->pos.order)return manual_error(out,409,"Close or cancel the existing manual position/order first");
    if(p->pos.cooldown>d.now)return manual_error(out,409,"Manual account cooldown");
    if(!manual_quote(&d,i,sign,usd,&quote))return manual_error(out,409,"Fresh data, tight spread, sufficient depth and whole lots required");
    if(p->ref.end-d.now<5000)return manual_error(out,409,"Funding rollover");
    Json *j=json_object_new_object();puti(j,"run",hub.id);putsj(j,"symbol",symbols[i]);putsj(j,"side",side);
    putb(j,"paper",true);puti(j,"quote_ms",d.now);puti(j,"expires_ms",d.now+10000);putn(j,"usd",usd);
    putn(j,"estimated_units",quote.units);putn(j,"estimated_entry",quote.entry);putn(j,"estimated_entry_fee",quote.entry_fee);
    putn(j,"estimated_roundtrip_cost_usd",quote.roundtrip_usd);putn(j,"estimated_roundtrip_cost_bp",quote.cost_bp);
    puti(j,"delay_ms",d.cfg.latency_ms);puti(j,"stop_bp",24);puti(j,"target_bp",45);puti(j,"max_hold_s",180);
    *out=encode(j);json_object_put(j);return 200;
}
