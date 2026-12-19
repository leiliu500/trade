#define _POSIX_C_SOURCE 200809L
#include "opportunity.h"
#include <json-c/json.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static json_object *get(json_object *o,const char *key){json_object *v=NULL;json_object_object_get_ex(o,key,&v);return v;}
int main(int argc,char **argv) {
    if(argc!=2){fprintf(stderr,"Usage: %s database-samples.ndjson\n",argv[0]);return 2;}
    FILE *f=fopen(argv[1],"r");if(!f){perror(argv[1]);return 1;}
    Opportunity state[2]={0};int64_t session=0,last_ts=0;char *line=NULL;size_t capacity=0;int rc=0;
    while(getline(&line,&capacity,f)>0) {
        json_object *row=json_tokener_parse(line);if(!row){rc=1;break;}
        int64_t sid=json_object_get_int64(get(row,"session_id")),ts=json_object_get_int64(get(row,"timestamp"));
        json_object *markets=get(row,"markets"),*config=get(row,"config");
        if(ts<last_ts||!json_object_is_type(markets,json_type_array)){json_object_put(row);rc=1;break;}
        if(sid!=session){memset(state,0,sizeof(state));session=sid;}last_ts=ts;
        double fee=json_object_get_double(get(config,"fee_bps")),slip=json_object_get_double(get(config,"slippage_bps"));
        for(size_t j=0;j<json_object_array_length(markets);j++) {
            json_object *m=json_object_array_get_idx(markets,j);const char *symbol=json_object_get_string(get(m,"symbol"));
            if(!symbol)continue;
            int i=!strcmp(symbol,"BTC/USD")?0:!strcmp(symbol,"ETH/USD")?1:-1;
            if(i<0)continue;
            double bid=json_object_get_double(get(m,"bid")),ask=json_object_get_double(get(m,"ask"));
            int64_t qt=json_object_get_int64(get(m,"quote_ts"));
            if(!json_object_get_boolean(get(m,"fresh"))||qt<=0||ts<qt||ts-qt>5000){opportunity_reset(&state[i]);continue;}
            int kind=opportunity_update(&state[i],ts,bid,ask,fee,slip);if(!kind)continue;
            Opportunity *o=&state[i];
            printf("{\"session_id\":%lld,\"timestamp\":%lld,\"symbol\":\"%s\",\"candidate\":\"%s\",\"momentum_30_bps\":%.10g,\"efficiency_30\":%.10g,\"range_120_bps\":%.10g,\"required_move_bps\":%.10g,\"range_coverage\":%.10g,\"breakout_bps\":%.10g,\"recovery\":%.10g,\"volatility_30_bps\":%.10g,\"momentum_threshold_bps\":%.10g}\n",
                (long long)sid,(long long)ts,symbol,opportunity_name(kind),o->momentum_30,o->efficiency_30,o->range_120,o->required_move,o->range_coverage,o->breakout_60,o->recovery,o->volatility_30,o->momentum_threshold);
        }
        json_object_put(row);
    }
    if(ferror(f))rc=1;
    free(line);fclose(f);return rc;
}
