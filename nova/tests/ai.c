#include "nova.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* Run the worker without API credentials, network calls or real delays. */
static uint64_t seconds;
static unsigned calls;
uint64_t __wrap_n_wall(void){return 1798388761000ULL+seconds*1000;}

static json_object *completed(void) {
  json_object *o=json_tokener_parse("{\"status\":\"completed\",\"output\":[{\"type\":\"message\",\"content\":[{\"type\":\"output_text\"}]}]}");
  json_object *msg=json_object_array_get_idx(n_member(o,"output"),0);
  json_object *part=json_object_array_get_idx(n_member(msg,"content"),0);
  json_object_object_add(part,"text",json_object_new_string(
    "{\"weights\":[0.5,0.25,0.25],\"threshold\":0.3,\"rationale\":\"test\","
    "\"min_hold_s\":120,\"reversal_s\":30,\"target_cost_multiple\":2}"));
  return o;
}
json_object *n_response(json_object *body,long *status,uint64_t *retry_after_s) {
  assert(*n_string(body,"model"));
  *retry_after_s=0;
  *status=429;
  switch(++calls) {
    case 1:
      assert(seconds==0);
      return json_tokener_parse("{\"error\":{\"code\":\"credit_balance_exhausted\",\"type\":\"insufficient_quota\",\"message\":\"private\"}}");
    case 2:
      assert(seconds==1800);
      *retry_after_s=300;
      return json_tokener_parse("{\"error\":{\"code\":\"rate_limit_exceeded\"}}");
    case 3:
      assert(seconds==2100);
      return completed(); /* An HTTP error can never authorize a policy. */
    case 4:
      assert(seconds==2340);
      *status=200;
      return completed();
    case 5:
      assert(seconds==2340);
      *status=200;
      return json_tokener_parse("{\"status\":\"incomplete\"}");
    case 6:
      assert(seconds==2340&&strstr(nr.ai_status,"Reviewing"));
      return NULL; /* Backoff reset on success. */
    case 7:
      assert(seconds==2460);
      *status=401;
      return NULL;
    case 8:
      assert(seconds==4260);
      *status=200;
      atomic_store(&nr.workers_stop,true);
      return completed();
    default:assert(false);return NULL;
  }
}
static void refresh(void) {
  nr.snapshot.now_ms=n_wall();
  for(int g=0;g<N_GROUPS;g++) {
    NAsset *a=&nr.snapshot.assets[g];
    a->samples=25;a->valid=true;a->recv_ms=n_wall();a->mid=100;a->bid=99;a->ask=101;
  }
}
int __wrap_usleep(useconds_t us) {
  assert(us==250000&&seconds<5000);
  assert(!strstr(nr.ai_status,"private"));
  if(seconds<1800)assert(calls==1&&strstr(nr.ai_status,"credits exhausted"));
  if(seconds<2340)for(int g=0;g<N_GROUPS;g++)assert(!nr.proposal_ready[g]);
  if(seconds>=2340&&seconds<2460)assert(calls==6&&nr.proposal_ready[0]&&!nr.proposal_ready[1]);
  if(seconds>=2460&&seconds<4260)assert(calls==7&&strstr(nr.ai_status,"access denied"));
  seconds++;
  refresh();
  return 0;
}
int main(void) {
  NConfig cfg;n_defaults(&cfg);
  n_init(&nr.snapshot,&cfg,n_wall());
  refresh();nr.ai_enabled=true;
  n_ai_worker(NULL);
  assert(calls==8&&nr.ai_calls==8&&nr.ai_errors==6);
  assert(!nr.ai_retry_ms&&strstr(nr.ai_status,"policy validated"));
  puts("NOVA: shared quota pause, rate limits, Retry-After, authorization, validation and recovery passed");
}
