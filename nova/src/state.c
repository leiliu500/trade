#include "nova.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
NRuntime nr = {.mu = PTHREAD_MUTEX_INITIALIZER};
json_object *n_member(json_object *o, const char *key) {
  json_object *v = NULL; if (json_object_is_type(o,json_type_object)) json_object_object_get_ex(o, key, &v); return v;
}
const char *n_string(json_object *o, const char *key) {
  json_object *v = n_member(o, key);
  return v && json_object_is_type(v, json_type_string) ? json_object_get_string(v) : "";
}
double n_number(json_object *o, const char *key) { return json_object_get_double(n_member(o, key)); }
#define NUM(o,k,v) json_object_object_add(o,k,json_object_new_double((double)(v)))
#define STR(o,k,v) json_object_object_add(o,k,json_object_new_string(v))
#define BOOL(o,k,v) json_object_object_add(o,k,json_object_new_boolean(v))
json_object *n_event_json(const NEvent *v) {
  json_object *o = json_object_new_object();
  NUM(o,"seq",v->seq); NUM(o,"at_ms",v->at_ms); NUM(o,"group",v->group);
  NUM(o,"agent",v->agent); STR(o,"symbol",v->symbol); STR(o,"kind",v->kind);
  STR(o,"reason",v->reason); NUM(o,"price",v->price); NUM(o,"qty",v->qty);
  NUM(o,"net",v->net); NUM(o,"fee",v->fee); NUM(o,"signal",v->signal); NUM(o,"latency_ms",v->latency_ms);
  NUM(o,"side",v->side);NUM(o,"funding",v->funding);
  return o;
}
static json_object *asset_json(const NEngine *e, const NAsset *a) {
  json_object *o = json_object_new_object();
  STR(o,"symbol",a->symbol); NUM(o,"group",a->group); NUM(o,"kind",a->kind);
  NUM(o,"bid",a->bid); NUM(o,"ask",a->ask); NUM(o,"bid_qty",a->bq); NUM(o,"ask_qty",a->aq);
  NUM(o,"mid",a->mid); NUM(o,"source_ms",a->source_ms); NUM(o,"recv_ms",a->recv_ms);
  NUM(o,"samples",a->samples); NUM(o,"impulse",a->impulse); NUM(o,"pressure",a->pressure);
  NUM(o,"flow",a->flow); NUM(o,"stretch",a->stretch); NUM(o,"strike",a->strike);
  NUM(o,"direction",a->direction); NUM(o,"expiry_ms",a->expiry_ms); BOOL(o,"eligible",a->eligible);
  BOOL(o,"fresh",a->valid && e->now_ms >= a->recv_ms && e->now_ms-a->recv_ms <= 5000);
  return o;
}
json_object *n_agent_context(const NEngine *e, int g) {
  json_object *o = json_object_new_object(), *agents = json_object_new_array();
  STR(o,"asset",n_groups[g]);
  json_object *cost=json_object_new_object();
  NUM(cost,"fee_bps_per_side",g<3?e->cfg.crypto_fee_bps:0);NUM(cost,"option_fee_per_contract",g>=3?e->cfg.option_fee:0);
  NUM(cost,"slippage_bps",e->cfg.slippage_bps);NUM(cost,"estimated_funding_bps_hour",g<3?e->cfg.funding_bps_hour:0);
  json_object_object_add(o,"cost_model",cost);
  json_object_object_add(o,"market_snapshot",asset_json(e,&e->assets[g]));
  for (int j = 0; j < 2; j++) {
    const NStats *s = &e->stats[g][j]; json_object *a = json_object_new_object(), *skips = json_object_new_object();
    NUM(a,"group",g); NUM(a,"agent",j); STR(a,"name",j ? "AI policy agent" : "Deterministic specialist");
    NUM(a,"entries",s->entries); NUM(a,"closed",s->closed); NUM(a,"wins",s->wins);
    NUM(a,"net",s->net); NUM(a,"gross",s->gross); NUM(a,"fees",s->fees);
    NUM(a,"funding",s->funding);
    NUM(a,"win_sum",s->win_sum); NUM(a,"loss_sum",s->loss_sum);
    NUM(a,"signal",s->signal); STR(a,"reason",s->reason);
    NUM(a,"mean_trade_net",s->closed ? s->net / s->closed : 0);
    for (int r = 0; r < N_REASONS; r++) NUM(skips,n_reasons[r],s->skipped[r]);
    json_object_object_add(a,"skips",skips); json_object_array_add(agents,a);
  }
  json_object_object_add(o,"performance",agents);
  json_object *memory = json_object_new_array();
  unsigned added = 0;
  for (uint64_t seq=e->event_seq; seq && e->event_seq-seq<N_EVENTS && added<30; seq--) {
    const NEvent *v=&e->events[(seq-1)%N_EVENTS];
    if (v->group==g && !strcmp(v->kind,"exit")) {json_object_array_add(memory,n_event_json(v)); added++;}
  }
  json_object_object_add(o,"execution_memory",memory);
  const NPolicy *p=&e->policies[g];
  json_object *policy=json_object_new_object(), *weights=json_object_new_array();
  for(int k=0;k<3;k++)json_object_array_add(weights,json_object_new_double(p->weights[k]));
  json_object_object_add(policy,"weights",weights); NUM(policy,"threshold",p->threshold);
  STR(policy,"model",p->model); STR(policy,"rationale",p->rationale);
  NUM(policy,"revision",p->revision); NUM(policy,"expires_ms",p->expires_ms);
  json_object_object_add(o,"ai_policy",policy);
  return o;
}
json_object *n_json(const NEngine *e) {
  json_object *o=json_object_new_object(), *assets=json_object_new_array(), *groups=json_object_new_array(),
    *positions=json_object_new_array(), *events=json_object_new_array(), *streams=json_object_new_array();
  STR(o,"system","NOVA"); STR(o,"execution","Kraken perpetuals + Alpaca options — local paper simulator");
  STR(o,"crypto_venue","Kraken perpetual futures");STR(o,"options_venue","Alpaca free IEX + indicative options");
  STR(o,"ledger","nova_perp_v2");
  STR(o,"profitability","Unproven; forward results include configured trading costs, exclude AI/hosting");
  NUM(o,"now_ms",e->now_ms); NUM(o,"started_ms",e->started_ms); NUM(o,"capital",e->cfg.capital);
  NUM(o,"cash",e->cash); NUM(o,"equity",e->equity); NUM(o,"net",e->equity-e->cfg.capital);
  NUM(o,"max_drawdown_pct",e->max_dd); NUM(o,"drawdown_limit_pct",e->cfg.drawdown_pct);
  BOOL(o,"halted",e->halted); BOOL(o,"storage_ok",e->storage_ok); NUM(o,"ticks",e->ticks); NUM(o,"invalid",e->invalid);
  NUM(o,"mean_decision_ns",e->ticks ? (double)e->decision_ns/e->ticks : 0);
  NUM(o,"max_decision_ns",e->decision_max_ns);
  NUM(o,"mean_fill_delay_ms",e->fills ? (double)e->fill_ms/e->fills : 0);
  uint64_t sum=0,p99=0; for(int b=0;b<32;b++){sum+=e->latency_buckets[b]; if(sum>=e->ticks*.99){p99=1ULL<<(b+1);break;}}
  NUM(o,"p99_decision_upper_ns",e->ticks ? p99 : 0);
  NUM(o,"market_open_ms",e->market_open_ms); NUM(o,"market_close_ms",e->market_close_ms);
  NUM(o,"calendar_checked_ms",e->calendar_checked_ms);
  NUM(o,"crypto_fee_bps",e->cfg.crypto_fee_bps); NUM(o,"option_fee_per_contract",e->cfg.option_fee);
  NUM(o,"funding_bps_hour",e->cfg.funding_bps_hour);
  double funding=0;for(int g=0;g<N_GROUPS;g++){funding+=e->positions[g].funding;for(int j=0;j<2;j++)funding+=e->stats[g][j].funding;}
  NUM(o,"estimated_funding",funding);
  NUM(o,"slippage_bps",e->cfg.slippage_bps); NUM(o,"crypto_size",e->cfg.crypto_size); NUM(o,"option_size",e->cfg.option_size);
  for(int i=0;i<N_ASSETS;i++) if(*e->assets[i].symbol)json_object_array_add(assets,asset_json(e,&e->assets[i]));
  for(int g=0;g<N_GROUPS;g++) {
    json_object_array_add(groups,n_agent_context(e,g));
    const NPosition *p=&e->positions[g]; if(p->asset<0)continue;
    const NAsset *a=&e->assets[p->asset]; json_object *v=json_object_new_object();
    NUM(v,"group",g); NUM(v,"agent",p->owner); STR(v,"symbol",a->symbol); NUM(v,"qty",p->qty);
    NUM(v,"entry",p->entry); NUM(v,"pending",p->pending); NUM(v,"opened_ms",p->opened_ms);
    NUM(v,"side",p->side);NUM(v,"funding",p->funding);NUM(v,"entry_fee",p->entry_fee);
    double px=(p->side>0?a->bid:a->ask)*(1-p->side*e->cfg.slippage_bps/10000);
    NUM(v,"unrealized",(px-p->entry)*p->qty*p->side*(g>=3?100:1)-p->entry_fee-p->funding-
      (g>=3 ? e->cfg.option_fee*p->qty : px*p->qty*e->cfg.crypto_fee_bps/10000));
    json_object_array_add(positions,v);
  }
  for(uint64_t s=e->event_seq;s && e->event_seq-s<150;s--)json_object_array_add(events,n_event_json(&e->events[(s-1)%N_EVENTS]));
  for(int ch=0;ch<3;ch++) {
    json_object *v=json_object_new_object(); BOOL(v,"connected",e->stream_up[ch]); STR(v,"status",e->stream_status[ch]);
    json_object_array_add(streams,v);
  }
  json_object_object_add(o,"assets",assets);json_object_object_add(o,"groups",groups);
  json_object_object_add(o,"positions",positions);json_object_object_add(o,"events",events);
  json_object_object_add(o,"streams",streams);
  return o;
}
void n_publish(NEngine *e) {
  e->storage_ok=!atomic_load(&nr.storage_failed);
  pthread_mutex_lock(&nr.mu);
  for(int g=0;g<N_GROUPS;g++) if(nr.proposal_ready[g]) {
    NPolicy *p=&nr.proposals[g];
    if(p->expires_ms>e->now_ms) {
      p->revision=e->policies[g].revision+1; e->policies[g]=*p;
      n_event(e,g,1,g,"ai_policy","Validated bounded policy",0,0,0,0,p->threshold,0);
    }
    nr.proposal_ready[g]=false;
  }
  nr.snapshot=*e;
  pthread_mutex_unlock(&nr.mu);
}
bool n_policy_validate(json_object *o, NPolicy *p) {
  json_object *w=n_member(o,"weights"), *t=n_member(o,"threshold");
  if(!w || !json_object_is_type(w,json_type_array) || json_object_array_length(w)!=3 || !t ||
      !(json_object_is_type(t,json_type_double)||json_object_is_type(t,json_type_int)))return false;
  double sum=0;
  for(int i=0;i<3;i++) {
    json_object *v=json_object_array_get_idx(w,i);
    if(!json_object_is_type(v,json_type_double)&&!json_object_is_type(v,json_type_int))return false;
    p->weights[i]=json_object_get_double(v);
    if(!isfinite(p->weights[i])||p->weights[i]<0||p->weights[i]>1)return false;
    sum+=p->weights[i];
  }
  p->threshold=json_object_get_double(t);
  if(fabs(sum-1)>.001||!isfinite(p->threshold)||p->threshold<.18||p->threshold>.65)return false;
  snprintf(p->rationale,sizeof(p->rationale),"%s",n_string(o,"rationale"));
  return *p->rationale != 0;
}
