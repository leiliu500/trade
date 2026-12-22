/* Sampled-path eligibility diagnostic, NOT a replay of fills or a P&L backtest.
   Input: ordered nova_market_samples payloads for symbol QQQ as JSON lines. */
#include "nova.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static NEngine engine;
int main(int argc,char **argv) {
  if(argc!=2){fputs("Usage: audit-nova-qqq qqq-samples.jsonl\n",stderr);return 2;}
  FILE *in=fopen(argv[1],"r");if(!in){perror(argv[1]);return 2;}
  NConfig cfg;n_defaults(&cfg);n_init(&engine,&cfg,0);
  char *line=NULL;size_t cap=0;unsigned samples=0,old_eligible=0,retained=0;
  json_object *blocks=json_object_new_object();NPolicy policy=n_baseline(4);
  while(getline(&line,&cap,in)>0) {
    json_object *row=json_tokener_parse(line);
    if(!row||strcmp(n_string(row,"symbol"),"QQQ")){fputs("Invalid QQQ sample\n",stderr);return 2;}
    uint64_t at=(uint64_t)n_number(row,"recv_ms"),before=engine.ticks;
    if(!samples){engine.market_open_ms=at;engine.market_close_ms=at+86400000;}
    engine.calendar_checked_ms=at;
    n_quote(&engine,4,n_number(row,"bid"),n_number(row,"ask"),n_number(row,"bid_qty"),
      n_number(row,"ask_qty"),(uint64_t)n_number(row,"source_ms"),at);
    if(engine.ticks==before){fputs("Invalid or unordered sample\n",stderr);return 2;}
    /* Keep the recorded score features; reconstruct path/noise from sampled quotes only. */
    json_object *features=n_member(row,"features");
    if(!json_object_is_type(features,json_type_array)||json_object_array_length(features)!=3)return 2;
    for(int k=0;k<3;k++)engine.ext.features[4].features[k]=json_object_get_double(json_object_array_get_idx(features,k));
    double score=n_signal(&engine,4,&policy);samples++;
    if(score>=policy.threshold||score<=-policy.threshold) {
      old_eligible++;const char *why=n_qqq_entry_block(&engine,score>0?1:-1);
      if(!why)retained++;
      else json_object_object_add(blocks,why,json_object_new_int((int)n_number(blocks,why)+1));
    }
    json_object_put(row);
  }
  free(line);fclose(in);
  json_object *result=json_object_new_object();
  json_object_object_add(result,"interpretation",json_object_new_string("Sampled eligibility observations, not independent trades or counterfactual profit. Contract availability, fill delay, risk, allocation and AI policies are not simulated."));
  json_object_object_add(result,"samples",json_object_new_int(samples));
  json_object_object_add(result,"baseline_score_eligible",json_object_new_int(old_eligible));
  json_object_object_add(result,"sustained_entry_eligible",json_object_new_int(retained));
  json_object_object_add(result,"blocked",blocks);
  puts(json_object_to_json_string_ext(result,JSON_C_TO_STRING_PRETTY));json_object_put(result);return 0;
}
