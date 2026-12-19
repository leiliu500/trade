#include "desk.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool settings(Limits *l) {
    struct Config {const char *key;double *dest,lo,hi;};
    double delay=l->latency_ms;
    struct Config env[]={
        {"PAPER_USD",&l->deposit,100,1e7},{"MAX_USD",&l->max_trade,10,1e6},
        {"MAX_LEVERAGE",&l->leverage,1,10},{"FUTURES_FEE_BP",&l->fee_bp,0,100},
        {"SLIPPAGE_BP",&l->slip_bp,0,100},{"RISK_PCT",&l->risk_pct,.01,2},
        {"HALT_PCT",&l->halt_pct,.1,25},{"ORDER_DELAY_MS",&delay,1,3000}};
    for(size_t i=0;i<sizeof env/sizeof *env;i++){
        const char *s=getenv(env[i].key);
        if(!s) continue;
        char *end;
        errno=0;
        double x=strtod(s,&end);
        if(errno||s==end||*end||!isfinite(x)||x<env[i].lo||x>env[i].hi){
            fprintf(stderr,"Invalid %s\n",env[i].key);return false;
        }
        *env[i].dest=x;
    }
    if(delay!=trunc(delay)) return false;
    l->latency_ms=(int)delay;
    return true;
}
static int replay(Desk *d,const char *spec,const char *tape,bool study) {
    Json *catalog=json_object_from_file(spec);
    Instrument contracts[NPAIR];
    if(!catalog||!parse_instruments(catalog,1,contracts)) {
        fprintf(stderr,"Invalid instrument file\n");json_object_put(catalog);return 1;
    }
    json_object_put(catalog);
    FILE *f=fopen(tape,"r");
    if(!f){perror(tape);return 1;}
    Frame *data=study?calloc(NPAIR*BATCH_ROWS,sizeof *data):NULL;
    if(study&&!data){fclose(f);return 1;}
    Time next=0;
    int count[NPAIR]={0};
    char *buf=NULL;
    size_t cap=0;
    ssize_t len;
    int rc=0;
    unsigned line=0;
    while((len=getline(&buf,&cap,f))>0){
        char *end=NULL;
        Time now=strtoll(buf,&end,10);
        ++line;
        if(now<=0||now<d->now||*end!=' '||buf[len-1]!='\n'){rc=1;break;}
        if(line==1){
            d->start=now;d->connected=true;
        }
        for(int i=0;i<NPAIR;i++){
            d->pairs[i].contract=contracts[i];
            d->pairs[i].contract.received=now; // frozen specifications supplied by the replay operator
        }
        if(!dispatch(d,now,end+1,len-(end+1-buf))){rc=1;break;}
        evaluate(d,now);
        if(study&&now>=next){
            for(int i=0;i<NPAIR;i++){
                if(count[i]<BATCH_ROWS&&capture_frame(d,i,&data[i*BATCH_ROWS+count[i]]))
                    count[i]++;
            }
            next=now+1000;
        }
    }
    if(!line||ferror(f)) rc=1;
    if(rc) fprintf(stderr,"Invalid tape or checksum at line %u\n",line);
    else{
        if(study) for(int i=0;i<NPAIR;i++){
            research(data+i*BATCH_ROWS,count[i],contracts+i,d->cfg,&d->pairs[i].progress);
        }
        Json *view=summary(d,0);
        puts(json_object_to_json_string_ext(view,JSON_C_TO_STRING_PLAIN));
        json_object_put(view);
    }
    free(data);free(buf);fclose(f);return rc;
}
static int study_frames(Desk *d,const char *spec,const char *file){
    Instrument contracts[NPAIR];
    Json *catalog=json_object_from_file(spec);
    bool valid=catalog&&parse_instruments(catalog,1,contracts);
    json_object_put(catalog);
    if(!valid){fprintf(stderr,"Invalid instrument file\n");return 1;}
    FILE *input=fopen(file,"r");
    if(!input){perror(file);return 1;}
    Frame *data=calloc(NPAIR*BATCH_ROWS,sizeof *data);
    if(!data){fclose(input);return 1;}
    int count[NPAIR]={0},reconstructed=0,rc=0;
    char *line=NULL;
    size_t capacity=0;
    while(getline(&line,&capacity,input)>0){
        Json *row=json_tokener_parse(line);
        int i=0;
        while(i<NPAIR&&strcmp(word(row,"symbol"),symbols[i])) i++;
        if(i==NPAIR){json_object_put(row);rc=1;break;}
        if(count[i]==BATCH_ROWS){json_object_put(row);continue;}
        Json *raw=field(row,"frame");
        Frame *v=data+i*BATCH_ROWS;
        int k=count[i];
        valid=parse_frame(raw,&v[k])&&(!k||v[k].now>v[k-1].now);
        if(valid&&json_object_array_length(field(raw,"x"))==9){
            restore_trailing_features(v,k);reconstructed++;
        }
        json_object_put(row);
        if(!valid){rc=1;break;}
        count[i]++;
    }
    if(ferror(input)) rc=1;
    if(!count[0]&&!count[1]) rc=1;
    if(!rc){
        for(int i=0;i<NPAIR;i++){
            research(data+i*BATCH_ROWS,count[i],contracts+i,d->cfg,&d->pairs[i].progress);
        }
        Json *view=summary(d,0);
        putsj(view,"analysis_source","sampled_frames");
        puti(view,"reconstructed_legacy_frames",reconstructed);
        puts(json_object_to_json_string_ext(view,JSON_C_TO_STRING_PLAIN));
        json_object_put(view);
    }else fprintf(stderr,"Invalid, empty or nonchronological frame file\n");
    free(data);free(line);fclose(input);return rc;
}
int main(int argc,char **argv){
    Limits limits=defaults();
    if(!settings(&limits)) return 2;
    Desk desk;
    reset(&desk,limits,argc>1?0:utc_ms());
    if(argc==4&&(!strcmp(argv[1],"--replay")||!strcmp(argv[1],"--study")))
        return replay(&desk,argv[2],argv[3],!strcmp(argv[1],"--study"));
    if(argc==4&&!strcmp(argv[1],"--frames")) return study_frames(&desk,argv[2],argv[3]);
    if(argc!=1){fprintf(stderr,"Usage: meridian [--replay|--study|--frames instruments.json input.ndjson]\n");return 2;}
#ifdef OFFLINE
    return 2;
#else
    return serve(&desk);
#endif
}
