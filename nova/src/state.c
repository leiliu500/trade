#include "nova.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>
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
static json_object *vector(const double *v) {
  json_object *a=json_object_new_array();for(int k=0;k<3;k++)json_object_array_add(a,json_object_new_double(v[k]));return a;
}
static json_object *meta_json(const NTradeMeta *m) {
  json_object *o=json_object_new_object();
  NUM(o,"strategy_version",m->strategy_version);NUM(o,"entry_seq",m->entry_seq);NUM(o,"opened_ms",m->opened_ms);
  NUM(o,"policy_revision",m->policy.revision);STR(o,"model",m->policy.model);STR(o,"rationale",m->policy.rationale);
  NUM(o,"threshold",m->policy.threshold);json_object_object_add(o,"weights",vector(m->policy.weights));
  json_object_object_add(o,"entry_features",vector(m->entry_features));json_object_object_add(o,"exit_features",vector(m->exit_features));
  NUM(o,"entry_price",m->entry_price);NUM(o,"entry_fee",m->entry_fee);
  NUM(o,"entry_underlying",m->entry_underlying);NUM(o,"entry_spread_bps",m->entry_spread_bps);NUM(o,"round_trip_cost_bps",m->cost_bps);
  NUM(o,"mfe_net_bps",m->mfe_bps);NUM(o,"mae_net_bps",m->mae_bps);
  NUM(o,"min_hold_s",m->exits.min_hold_s);NUM(o,"reversal_s",m->exits.reversal_s);NUM(o,"target_cost_multiple",m->exits.target_cost_multiple);
  return o;
}
static const NEvent *paired_entry(const NEngine *e,const NEvent *v) {
  if(!v->seq||v->seq>e->event_seq||e->event_seq-v->seq>=N_EVENTS)return NULL;
  if(!strcmp(v->kind,"entry"))return v;
  if(strcmp(v->kind,"exit")&&strcmp(v->kind,"exit_intent"))return NULL;
  uint64_t seq=e->ext.event_meta[(v->seq-1)%N_EVENTS].entry_seq;
  if(!seq||seq>=v->seq||e->event_seq-seq>=N_EVENTS)return NULL;
  const NEvent *entry=&e->events[(seq-1)%N_EVENTS];
  if(entry->seq!=seq||strcmp(entry->kind,"entry")||entry->group!=v->group||entry->agent!=v->agent||
      strcmp(entry->symbol,v->symbol)||entry->side!=v->side||entry->qty!=v->qty)return NULL;
  return entry;
}
const char *n_entry_rule(const NEngine *e,const NEvent *v) {
  const NEvent *entry=paired_entry(e,v);return entry?entry->reason:NULL;
}
/* Snapshot-only recent feedback. Never infer a rule from today's configuration
   when the actual entry event has rolled out of the bounded checkpoint ring. */
void n_entry_rule_stats(const NEngine *e,int g,int agent,const char *rule,NStats *s,uint64_t *unmatched) {
  memset(s,0,sizeof(*s));if(unmatched)*unmatched=0;
  for(uint64_t seq=e->event_seq;seq&&e->event_seq-seq<N_EVENTS;seq--) {
    const NEvent *v=&e->events[(seq-1)%N_EVENTS];
    if(v->seq!=seq||v->group!=g||v->agent!=agent)continue;
    if(!strcmp(v->kind,"entry")&&!strcmp(v->reason,rule))s->entries++;
    if(strcmp(v->kind,"exit"))continue;
    const NEvent *entry=paired_entry(e,v);
    if(!entry){if(unmatched)(*unmatched)++;continue;}
    if(strcmp(entry->reason,rule))continue;
    s->closed++;s->wins+=v->net>0;s->net+=v->net;
    s->fees+=entry->fee+v->fee;s->funding+=v->funding;
    s->gross+=v->net+entry->fee+v->fee+v->funding;
    s->win_sum+=fmax(0,v->net);s->loss_sum+=fmax(0,-v->net);
  }
}
static json_object *rule_stats_json(const NEngine *e,int g,int agent,const char *rule) {
  const NRuleTotals *totals=N_TOTALS(e,g);
  NStats s;n_rule_stats(e,g,agent,rule,&s);
  json_object *o=json_object_new_object();STR(o,"entry_rule",g==3&&!agent&&!strcmp(rule,N_EARLIER_ENTRY_RULE)?
    "Earlier SPY deterministic rules":g<3&&!strcmp(rule,N_EARLIER_ENTRY_RULE)?
    "Earlier crypto rules":g==4&&!agent&&!strcmp(rule,N_EARLIER_ENTRY_RULE)?
    "Earlier QQQ deterministic rules":rule);
  STR(o,"scope","Full-ledger entry-rule totals, retained across restarts; not a controlled comparison");
  BOOL(o,"history_complete",totals->ready);
  NUM(o,"unmatched_closes",totals->stats[2][agent].closed);
  NUM(o,"entries",s.entries);NUM(o,"closed",s.closed);NUM(o,"wins",s.wins);
  NUM(o,"net",s.net);NUM(o,"fees",s.fees);NUM(o,"gross",s.gross);NUM(o,"funding",s.funding);
  NUM(o,"mean_trade_net",s.closed?s.net/s.closed:0);NUM(o,"win_sum",s.win_sum);NUM(o,"loss_sum",s.loss_sum);
  json_object_object_add(o,"profit_factor",s.loss_sum>0?json_object_new_double(s.win_sum/s.loss_sum):NULL);
  return o;
}
json_object *n_event_detail(const NEngine *e,const NEvent *v) {
  json_object *o=n_event_json(v);const NTradeMeta *m=&e->ext.event_meta[(v->seq-1)%N_EVENTS];
  json_object_object_add(o,"decision",meta_json(m));
  NUM(o,"held_ms",m->opened_ms&&v->at_ms>=m->opened_ms?v->at_ms-m->opened_ms:0);
  if(!strcmp(v->kind,"entry")||!strcmp(v->kind,"exit")||!strcmp(v->kind,"exit_intent")) {
    const char *rule=n_entry_rule(e,v);STR(o,"entry_rule",rule?rule:"Unknown: paired entry unavailable in recent events");
    BOOL(o,"entry_rule_matched",rule!=NULL);
  }
  return o;
}
json_object *n_capture_json(const NCapture *v) {
  json_object *o=json_object_new_object();NUM(o,"seq",v->seq);NUM(o,"recv_ms",v->at_ms);NUM(o,"source_ms",v->source_ms);
  STR(o,"symbol",v->symbol);NUM(o,"bid",v->bid);NUM(o,"ask",v->ask);NUM(o,"bid_qty",v->bq);NUM(o,"ask_qty",v->aq);
  NUM(o,"flow",v->flow);json_object_object_add(o,"features",vector(v->features));return o;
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
  STR(o,"asset",n_groups[g]);NUM(o,"strategy_version",N_VERSION);
  if(g<3) {
    const NCryptoTrend *t=&e->trend[g];
    uint64_t last=t->count?t->at[(t->first+t->count-1)%N_TREND_POINTS]:0;
    uint64_t elapsed=t->count&&e->assets[g].valid&&e->now_ms-last<=5000?last-t->at[t->first]:0;
    STR(o,"entry_rules",N_CRYPTO_ENTRY_RULE ". Both agents can enter on a pullback recovery, strong momentum "
        "continuation or sideways range reversal. The same setup and frozen score must qualify at fill.");
    NCryptoPath p=n_crypto_path(e,g);
    json_object *path=json_object_new_object();
    BOOL(path,"ready",p.ready);
    NUM(path,"prior_14m_bps",p.prior14);NUM(path,"prior_4m_bps",p.prior4);
    NUM(path,"move_60s_bps",p.move60);NUM(path,"move_15s_bps",p.move15);
    NUM(path,"location_60s",p.location);NUM(path,"efficiency_60s",e->ext.features[g].efficiency);
    NUM(path,"prior_high",p.prior_high);NUM(path,"prior_low",p.prior_low);
    NUM(path,"range_start",p.range_start);NUM(path,"mid_15s_ago",p.mid15);
    for(int side=-1;side<=1;side+=2) {
      NCryptoSetup setup;
      const char *why=n_crypto_setup(e,g,side,&e->ext.features[g],NULL,&setup);
      STR(path,side>0?"long_setup":"short_setup",n_crypto_setup_name(setup));
      if(why)STR(path,side>0?"long_block":"short_block",why);
    }
    json_object_object_add(o,"crypto_path",path);
    NUM(o,"trend_observed_s",fmin(900,elapsed/1000.));
    NUM(o,"trend_bps",elapsed>=N_CRYPTO_TREND_MS?n_crypto_trend(e,g):0);
    NUM(o,"entry_cost_bps",e->assets[g].valid?n_crypto_cost(e,g):0);
    NUM(o,"cooldown_s",N_CRYPTO_COOLDOWN_MS/1000);
  }
  if(g==3) {
    STR(o,"entry_rules","Deterministic " N_SPY_ENTRY_RULE " requires aligned acceptance or a sustained reclaim. "
        "AI uses " N_SPY_RECHECK_RULE ". Both recheck the frozen threshold at fill.");
    const NFeatures *sample=&e->ext.features[g];
    double values[3];n_spy_indicators(sample,values);
    json_object_object_add(o,"deterministic_features",vector(values));
    NSpyPath path=n_spy_path(sample);
    json_object *metrics=json_object_new_object();
    BOOL(metrics,"ready",path.ready&&e->assets[g].valid&&e->now_ms-sample->sampled_ms<=2000);
    NUM(metrics,"signed_r2_20s",path.trend);
    NUM(metrics,"momentum_noise_5s",path.momentum);
    NUM(metrics,"range_location_20s",path.location);
    json_object_object_add(o,"spy_path",metrics);
  }
  if(g==4) {
    STR(o,"entry_rules","Both agents use " N_QQQ_ENTRY_RULE " checks. Deterministic " N_QQQ_TREND_RULE
        " additionally checks 20/60/180s alignment, momentum, breakout failure and premium costs at intent and fill.");
    NQQQPath p=n_qqq_path(e);
    json_object *path=json_object_new_object();
    BOOL(path,"ready",p.ready);
    NUM(path,"move_20s_bps",p.move20);NUM(path,"move_60s_bps",p.move60);NUM(path,"move_180s_bps",p.move180);
    NUM(path,"acceleration_bps",p.acceleration);NUM(path,"move_5s_bps",p.move5);
    BOOL(path,"failed_up",p.failed_up);BOOL(path,"failed_down",p.failed_down);
    json_object_object_add(o,"qqq_path",path);
  }
  const NFeatures *f=&e->ext.features[g];json_object *features=json_object_new_array();
  for(int k=0;k<3;k++){json_object *v=json_object_new_object();STR(v,"name",n_feature_name(g,k));NUM(v,"value",f->features[k]);json_object_array_add(features,v);}
  json_object_object_add(o,"features",features);NUM(o,"noise_bps",f->noise_bps);NUM(o,"observed_range_bps",f->range_bps);
  NUM(o,"anchor",f->anchor);NUM(o,"observed_since_ms",f->observed_ms);NUM(o,"opening_high",f->opening_high);NUM(o,"opening_low",f->opening_low);
  STR(o,"anchor_source",g<3?"Not used":f->volume>0?"Observed IEX trade VWAP (single venue)":"Observed quote average (no trade volume)");
  BOOL(o,"partial_session",f->partial_session);
  json_object *contracts=json_object_new_array();
  if(g>=3)for(int i=5;i<N_ASSETS;i++)if(e->assets[i].group==g&&e->assets[i].eligible) {
    const NAsset *a=&e->assets[i];
    json_object *contract=asset_json(e,a);
    if(g==4&&a->valid&&e->now_ms-a->recv_ms<=5000) {
      NUM(contract,"premium_range_bps",n_qqq_range(e,i));
      NUM(contract,"round_trip_cost_bps",n_option_cost(e,a));
    }
    json_object_array_add(contracts,contract);
  }
  json_object_object_add(o,"option_candidates",contracts);
  STR(o,"option_sensitivity_status","Greeks/IV unavailable; no modeled sensitivity or executable edge claimed");
  json_object *position=meta_json(&e->ext.trades[g]);
  NUM(position,"qty",e->positions[g].qty);NUM(position,"side",e->positions[g].side);NUM(position,"pending",e->positions[g].pending);
  if(g>=3&&e->positions[g].asset>=5&&e->positions[g].qty>0) {
    const NPosition *p=&e->positions[g];const NAsset *a=&e->assets[p->asset];
    STR(position,"symbol",a->symbol);NUM(position,"option_direction",a->direction);
    NUM(position,"bid",a->bid);NUM(position,"ask",a->ask);
    double price=a->bid*(1-e->cfg.slippage_bps/10000);
    NUM(position,"unrealized_net",(price-p->entry)*p->qty*100-p->entry_fee-e->cfg.option_fee*p->qty);
    BOOL(position,"mark_fresh",a->valid&&e->now_ms>=a->recv_ms&&e->now_ms-a->recv_ms<=5000&&
      a->source_ms<=e->now_ms+1000&&(a->source_ms>=e->now_ms||e->now_ms-a->source_ms<=5000));
  }
  if(e->positions[g].qty>0&&e->positions[g].asset>=0&&e->positions[g].asset<N_ASSETS) {
    const NPosition *p=&e->positions[g];
    const NAsset *a=&e->assets[p->asset];
    uint64_t seq=e->ext.trades[g].entry_seq;
    const NRuleTotals *totals=N_TOTALS(e,g);
    const NEvent *entry=totals->ready&&totals->open?&totals->entry:
      seq&&seq<=e->event_seq&&e->event_seq-seq<N_EVENTS?&e->events[(seq-1)%N_EVENTS]:NULL;
    const char *rule=entry&&entry->seq==seq&&entry->group==g&&entry->agent==p->owner&&
      !strcmp(entry->symbol,a->symbol)&&!strcmp(entry->kind,"entry")?entry->reason:NULL;
    STR(position,"entry_rule",rule?rule:"Unknown: paired entry unavailable in recent events");
  }
  BOOL(position,"active",e->positions[g].asset>=0);json_object_object_add(o,"open_position_policy",position);
  json_object *cost=json_object_new_object();
  NUM(cost,"fee_bps_per_side",g<3?e->cfg.crypto_fee_bps:0);NUM(cost,"option_fee_per_contract",g>=3?e->cfg.option_fee:0);
  NUM(cost,"slippage_bps",e->cfg.slippage_bps);NUM(cost,"estimated_funding_bps_hour",g<3?e->cfg.funding_bps_hour:0);
  json_object_object_add(o,"cost_model",cost);
  json_object_object_add(o,"market_snapshot",asset_json(e,&e->assets[g]));
  for (int j = 0; j < 2; j++) {
    const NStats *s = &e->stats[g][j]; json_object *a = json_object_new_object(), *skips = json_object_new_object();
    const NStats *cur=&e->ext.performance[g][j];json_object *v3=json_object_new_object();
    NUM(v3,"entries",cur->entries);NUM(v3,"closed",cur->closed);NUM(v3,"wins",cur->wins);NUM(v3,"net",cur->net);
    NUM(v3,"gross",cur->gross);NUM(v3,"fees",cur->fees);NUM(v3,"funding",cur->funding);NUM(v3,"win_sum",cur->win_sum);NUM(v3,"loss_sum",cur->loss_sum);
    json_object_object_add(a,"current_strategy",v3);
    json_object_object_add(a,"entry_rule_performance",rule_stats_json(e,g,j,n_current_rule(g,j)));
    json_object_object_add(a,"earlier_entry_rule_performance",rule_stats_json(e,g,j,N_EARLIER_ENTRY_RULE));
    NUM(a,"group",g); NUM(a,"agent",j); STR(a,"name",j ? "AI policy agent" : "Deterministic specialist");
    NUM(a,"entries",s->entries); NUM(a,"closed",s->closed); NUM(a,"wins",s->wins);
    NUM(a,"net",s->net); NUM(a,"gross",s->gross); NUM(a,"fees",s->fees);
    NUM(a,"funding",s->funding);
    NUM(a,"win_sum",s->win_sum); NUM(a,"loss_sum",s->loss_sum);
    NUM(a,"signal",s->signal); STR(a,"reason",s->reason);
    NUM(a,"mean_trade_net",s->closed ? s->net / s->closed : 0);
    for (int r = 0; r < N_REASONS; r++) NUM(skips,n_reasons[r],cur->skipped[r]);
    json_object_object_add(a,"skips",skips); json_object_array_add(agents,a);
  }
  json_object_object_add(o,"performance",agents);
  json_object *memory = json_object_new_array();
  unsigned added = 0;
  for (uint64_t seq=e->event_seq; seq && e->event_seq-seq<N_EVENTS && added<30; seq--) {
    const NEvent *v=&e->events[(seq-1)%N_EVENTS];
    if (v->group==g && !strcmp(v->kind,"exit")) {json_object_array_add(memory,n_event_detail(e,v)); added++;}
  }
  json_object_object_add(o,"execution_memory",memory);
  const NPolicy *p=&e->policies[g];
  json_object *policy=json_object_new_object(), *weights=json_object_new_array();
  for(int k=0;k<3;k++)json_object_array_add(weights,json_object_new_double(p->weights[k]));
  json_object_object_add(policy,"weights",weights); NUM(policy,"threshold",p->threshold);
  STR(policy,"model",p->model); STR(policy,"rationale",p->rationale);
  NExitPolicy effective=g<3?n_exit_defaults(g):e->ext.exits[g];
  NUM(policy,"min_hold_s",effective.min_hold_s);NUM(policy,"reversal_s",effective.reversal_s);
  NUM(policy,"target_cost_multiple",e->ext.exits[g].target_cost_multiple);
  NUM(policy,"revision",p->revision); NUM(policy,"expires_ms",p->expires_ms);
  json_object_object_add(o,"ai_policy",policy);
  return o;
}
json_object *n_json(const NEngine *e) {
  json_object *o=json_object_new_object(), *assets=json_object_new_array(), *groups=json_object_new_array(),
    *positions=json_object_new_array(), *events=json_object_new_array(), *streams=json_object_new_array();
  STR(o,"system","NOVA"); STR(o,"execution","Kraken perpetuals + Alpaca options — local paper simulator");
  STR(o,"crypto_venue","Kraken perpetual futures");STR(o,"options_venue","Alpaca free IEX + indicative options");
  STR(o,"ledger","nova_perp_v2"); /* Ledger identity remains stable through strategy migration. */
  NUM(o,"strategy_version",N_VERSION);NUM(o,"strategy_since_ms",e->ext.since_ms);NUM(o,"strategy_since_seq",e->ext.since_seq);
  NUM(o,"captured_samples",e->ext.capture_seq);STR(o,"capture_mode","At most one quote per instrument per second; sampled, not tick-complete");
  STR(o,"profitability","Unproven; forward results include configured trading costs, exclude AI/hosting");
  NUM(o,"now_ms",e->now_ms); NUM(o,"started_ms",e->started_ms); NUM(o,"capital",e->cfg.capital);
  NUM(o,"cash",e->cash); NUM(o,"equity",e->equity); NUM(o,"net",e->equity-e->cfg.capital);
  NUM(o,"max_drawdown_pct",e->max_dd); NUM(o,"drawdown_limit_pct",n_drawdown_limit(e));
  NUM(o,"checkpoint_version",e->version);BOOL(o,"daily_risk_enabled",e->daily_risk.enabled);
  NUM(o,"risk_next_reset_ms",e->daily_risk.next_reset_ms);BOOL(o,"risk_renewal_pending",n_daily_risk_pending(e));
  STR(o,"risk_reset_schedule",e->daily_risk.enabled?"00:00 UTC daily; waits until flat with healthy storage":"Explicit operator resume only");
  NUM(o,"risk_peak",e->peak);NUM(o,"current_drawdown_pct",e->peak>0?100*(e->peak-e->equity)/e->peak:0);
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
    json_object_object_add(v,"decision",meta_json(&e->ext.trades[g]));
    NUM(v,"stop_bps",p->stop_bps);NUM(v,"target_bps",p->target_bps);
    NUM(v,"group",g); NUM(v,"agent",p->owner); STR(v,"symbol",a->symbol); NUM(v,"qty",p->qty);
    NUM(v,"entry",p->entry); NUM(v,"pending",p->pending); NUM(v,"opened_ms",p->opened_ms);
    NUM(v,"side",p->side);NUM(v,"funding",p->funding);NUM(v,"entry_fee",p->entry_fee);
    double px=(p->side>0?a->bid:a->ask)*(1-p->side*e->cfg.slippage_bps/10000);
    NUM(v,"unrealized",(px-p->entry)*p->qty*p->side*(g>=3?100:1)-p->entry_fee-p->funding-
      (g>=3 ? e->cfg.option_fee*p->qty : px*p->qty*e->cfg.crypto_fee_bps/10000));
    json_object_array_add(positions,v);
  }
  for(uint64_t s=e->event_seq;s && e->event_seq-s<150;s--)json_object_array_add(events,n_event_detail(e,&e->events[(s-1)%N_EVENTS]));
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
      p->revision=e->policies[g].revision+1; e->policies[g]=*p; e->ext.exits[g]=nr.proposal_exits[g];
      if(g<3) {
        e->ext.exits[g].min_hold_s=n_exit_defaults(g).min_hold_s;
        e->ext.exits[g].reversal_s=n_exit_defaults(g).reversal_s;
      }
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

bool n_exit_validate(json_object *o,NExitPolicy *p) {
  const char *keys[]={"min_hold_s","reversal_s","target_cost_multiple"};
  double *values[]={&p->min_hold_s,&p->reversal_s,&p->target_cost_multiple};
  const double lo[]={120,15,2},hi[]={600,90,4};
  for(int k=0;k<3;k++) {
    json_object *v=n_member(o,keys[k]);
    if(!json_object_is_type(v,json_type_int)&&!json_object_is_type(v,json_type_double))return false;
    *values[k]=json_object_get_double(v);
    if(!isfinite(*values[k])||*values[k]<lo[k]||*values[k]>hi[k])return false;
  }
  return true;
}
bool n_upgrade(NEngine *e,const void *data,size_t len) {
  unsigned version=0;if(len<sizeof(version))return false;memcpy(&version,data,sizeof(version));
  if((version==N_CHECKPOINT_VERSION&&len==N_CHECKPOINT_BYTES)||(version==4&&len==offsetof(NEngine,rule_totals))){
    memset(e,0,sizeof(*e));memcpy(e,data,len);e->version=N_CHECKPOINT_VERSION;
    return !e->daily_risk.enabled||(isfinite(e->daily_risk.drawdown_pct)&&e->daily_risk.drawdown_pct>0&&
      e->daily_risk.drawdown_pct<=10&&e->daily_risk.next_reset_ms&&e->daily_risk.next_reset_ms%86400000==0);
  }
  if(version==3&&len==offsetof(NEngine,daily_risk)) {
    memset(e,0,sizeof(*e));memcpy(e,data,len);e->version=N_CHECKPOINT_VERSION;return true;
  }
  if(version!=2||len!=offsetof(NEngine,ext))return false;
  memset(e,0,sizeof(*e));memcpy(e,data,len);e->version=N_CHECKPOINT_VERSION;
  e->ext.since_ms=n_wall();e->ext.since_seq=e->event_seq;
  for(int g=0;g<N_GROUPS;g++) {
    e->ext.exits[g]=n_exit_defaults(g);
    NTradeMeta *m=&e->ext.trades[g];m->strategy_version=2;m->policy=e->policies[g];m->opened_ms=e->positions[g].opened_ms;m->entry_price=e->positions[g].entry;m->entry_fee=e->positions[g].entry_fee;
    /* Existing positions retain v2 exits; v2 AI weights cannot be reused for v3 feature meanings. */
    memset(&e->policies[g],0,sizeof(e->policies[g]));
  }
  return true;
}
