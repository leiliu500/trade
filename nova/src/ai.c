#include "nova.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static bool read_text(const char *path,char *out,size_t cap) {
  FILE *f=fopen(path,"rb");if(!f)return false;
  size_t n=fread(out,1,cap-1,f);bool ok=!ferror(f)&&feof(f);out[n]=0;fclose(f);return ok;
}
static json_object *schema(void) {
  return json_tokener_parse("{\"type\":\"object\",\"properties\":{\"weights\":{\"type\":\"array\",\"items\":{\"type\":\"number\"},\"minItems\":3,\"maxItems\":3},\"threshold\":{\"type\":\"number\"},\"min_hold_s\":{\"type\":\"number\"},\"reversal_s\":{\"type\":\"number\"},\"target_cost_multiple\":{\"type\":\"number\"},\"rationale\":{\"type\":\"string\"}},\"required\":[\"weights\",\"threshold\",\"min_hold_s\",\"reversal_s\",\"target_cost_multiple\",\"rationale\"],\"additionalProperties\":false}");
}
static const char *select_model(const NEngine *e,int g) {
  /* Cost-aware router: routine bounded policy selection vs. loss diagnosis. */
  const NStats *s=&e->ext.performance[g][1];
  NStats cohort;
  if(g==4||g<3){n_rule_stats(e,g,1,n_current_rule(g,1),&cohort);s=&cohort;}
  return s->closed>=10&&s->net<0?"gpt-6.2-sol":"gpt-6-luna";
}
static json_object *output(json_object *response) {
  if(strcmp(n_string(response,"status"),"completed"))return NULL;
  json_object *arr=n_member(response,"output");
  if(!json_object_is_type(arr,json_type_array))return NULL;
  for(size_t i=0;i<json_object_array_length(arr);i++) {
    json_object *msg=json_object_array_get_idx(arr,i),*content=n_member(msg,"content");
    if(strcmp(n_string(msg,"type"),"message"))continue;
    if(!json_object_is_type(content,json_type_array))continue;
    for(size_t j=0;j<json_object_array_length(content);j++) {
      json_object *part=json_object_array_get_idx(content,j);
      if(!strcmp(n_string(part,"type"),"output_text"))return json_tokener_parse(n_string(part,"text"));
    }
  }
  return NULL;
}
/* A single API key serves all assets. Never put provider messages, request
   bodies or identifiers into the public snapshot or logs. Called under nr.mu. */
static void failed_review(int g,long status,json_object *response,uint64_t retry_after_s,
                          uint64_t *rate_delay_s) {
  json_object *error=n_member(response,"error");
  const char *code=n_string(error,"code"),*type=n_string(error,"type");
  const char *reason=NULL;
  uint64_t pause=0;
  if(!strcmp(code,"credit_balance_exhausted")||!strcmp(code,"insufficient_quota")||
     !strcmp(type,"insufficient_quota")||!strcmp(code,"billing_hard_limit_reached")) {
    reason=!strcmp(code,"credit_balance_exhausted")?"OpenAI credits exhausted. Add API credits":
      "OpenAI quota exhausted. Check API billing and limits";
    pause=1800;
  } else if(status==401||status==403) {
    reason="OpenAI access denied. Check API key and permissions";
    pause=1800;
  } else if(status==429) {
    reason="OpenAI rate limit";
    pause=*rate_delay_s;
    *rate_delay_s=pause<900?pause*2:1800;
  } else if(status==503&&retry_after_s) {
    reason="OpenAI temporarily unavailable";
    pause=120;
  }
  nr.ai_errors++;
  if(pause) {
    if(retry_after_s>pause)pause=retry_after_s;
    nr.ai_retry_ms=n_wall()+pause*1000;
    snprintf(nr.ai_status,sizeof(nr.ai_status),"AI reviews paused (HTTP %ld). %s",status,reason);
    fprintf(stderr,"NOVA %s. Retrying in %llus\n",nr.ai_status,(unsigned long long)pause);
  } else {
    const char *detail=status==200?"invalid or incomplete policy":status?"API request failed":"network request failed";
    snprintf(nr.ai_status,sizeof(nr.ai_status),"%s %s (HTTP %ld). Deterministic agents continue",n_groups[g],detail,status);
  }
}
void *n_ai_worker(void *arg) {
  (void)arg;uint64_t next[N_GROUPS]={0};
  uint64_t rate_delay_s=120;
  const char *files[N_GROUPS]={"btc","eth","sol","spy","qqq"};
  char skill[6000];
  if(!read_text("nova/skills/ai-policy.md",skill,sizeof(skill))) {
    pthread_mutex_lock(&nr.mu);strcpy(nr.ai_status,"AI disabled: required skill file missing");pthread_mutex_unlock(&nr.mu);return NULL;
  }
  while(!atomic_load(&nr.workers_stop)) {
    for(int g=0;g<N_GROUPS&&!atomic_load(&nr.workers_stop);g++) {
      uint64_t now=n_wall();
      if(!nr.ai_enabled||now<nr.ai_retry_ms)break;
      if(now<next[g])continue;
      NEngine *e=malloc(sizeof(*e));if(!e)return NULL;
      pthread_mutex_lock(&nr.mu);*e=nr.snapshot;pthread_mutex_unlock(&nr.mu);
      if(e->assets[g].samples<20||!e->assets[g].valid||now-e->assets[g].recv_ms>5000||!e->storage_ok){free(e);continue;}
      char path[128],knowledge[6000];snprintf(path,sizeof(path),"nova/knowledge/%s.md",files[g]);
      if(!read_text(path,knowledge,sizeof(knowledge))){free(e);next[g]=now+60000;continue;}
      const char *model=select_model(e,g);
      json_object *input=n_agent_context(e,g);
      json_object_object_add(input,"knowledge",json_object_new_string(knowledge));
      json_object_object_add(input,"execution_mode",json_object_new_string(g<3?"Kraken linear perpetual futures; long/short, fully collateralized local paper. 5 bps taker each side; 1 bp/hour estimated funding cost, no invented credits.":"Free indicative option quotes; paper results are not executable OPRA evidence"));
      json_object *body=json_object_new_object(),*text=json_object_new_object(),*format=json_object_new_object(),*reasoning=json_object_new_object();
      json_object_object_add(body,"model",json_object_new_string(model));
      json_object_object_add(body,"instructions",json_object_new_string(skill));
      json_object_object_add(body,"input",json_object_new_string(json_object_to_json_string_ext(input,JSON_C_TO_STRING_PLAIN)));
      json_object_object_add(body,"max_output_tokens",json_object_new_int(1800));
      json_object_object_add(body,"store",json_object_new_boolean(false));
      json_object_object_add(reasoning,"effort",json_object_new_string("low"));json_object_object_add(body,"reasoning",reasoning);
      json_object_object_add(format,"type",json_object_new_string("json_schema"));
      json_object_object_add(format,"name",json_object_new_string("asset_policy"));
      json_object_object_add(format,"strict",json_object_new_boolean(true));
      json_object_object_add(format,"schema",schema());json_object_object_add(text,"format",format);json_object_object_add(body,"text",text);
      pthread_mutex_lock(&nr.mu);nr.ai_retry_ms=0;snprintf(nr.ai_status,128,"Reviewing %s using %s",n_groups[g],model);nr.ai_calls++;pthread_mutex_unlock(&nr.mu);
      long status;uint64_t retry_after_s;
      json_object *response=n_response(body,&status,&retry_after_s);
      json_object *proposal=status==200&&response?output(response):NULL;
      NPolicy p={0};NExitPolicy exits={0};bool valid=proposal&&n_policy_validate(proposal,&p)&&n_exit_validate(proposal,&exits);
      pthread_mutex_lock(&nr.mu);
      if(status==200)rate_delay_s=120;
      if(valid) {
        p.expires_ms=n_wall()+3600000;snprintf(p.model,64,"%s",model);
        nr.proposals[g]=p;nr.proposal_exits[g]=exits;nr.proposal_ready[g]=true;
        snprintf(nr.ai_status,128,"%s policy validated; %s",n_groups[g],model);
      } else failed_review(g,status,response,retry_after_s,&rate_delay_s);
      if(status==200&&response)nr.ai_tokens+=(uint64_t)n_number(n_member(response,"usage"),"total_tokens");
      pthread_mutex_unlock(&nr.mu);
      json_object_put(proposal);json_object_put(response);json_object_put(body);json_object_put(input);free(e);
      next[g]=n_wall()+(valid?600000:120000);
    }
    usleep(250000);
  }
  return NULL;
}
