#include "nova.h"
#include <math.h>
#include <string.h>

const char *n_current_rule(int group,int agent) {
  if(group==4&&!agent)return N_QQQ_TREND_RULE;
  if(group==3)return agent?N_SPY_RECHECK_RULE:N_SPY_ENTRY_RULE;
  return group<3?N_CRYPTO_ENTRY_RULE:N_QQQ_ENTRY_RULE;
}
static int bucket(int group,int agent,const char *rule) {
  if(!strcmp(rule,N_EARLIER_ENTRY_RULE)||
     (group<3&&(!strcmp(rule,N_CRYPTO_TREND_RULE)||!strcmp(rule,N_CRYPTO_RESUME_RULE)))||
     (group==4&&!agent&&!strcmp(rule,N_QQQ_ENTRY_RULE))||
     (group==3&&!agent&&(!strcmp(rule,N_SPY_RECHECK_RULE)||!strcmp(rule,N_SPY_DIRECTIONAL_RULE))))return 0;
  return !strcmp(rule,n_current_rule(group,agent))?1:2;
}
static bool close_enough(double a,double b) { return isfinite(a)&&isfinite(b)&&fabs(a-b)<1e-7; }

/* Same accumulator for real execution and ordered full-ledger restoration.
   No ring scan, allocation or database work occurs on the decision path. */
bool n_rule_record(NRuleTotals *t,const NEvent *v,uint64_t entry_seq) {
  if(strcmp(v->kind,"entry")&&strcmp(v->kind,"exit"))return true;
  if(v->group<0||v->group>=N_GROUPS)return false;
  if(!t->ready||v->agent<0||v->agent>1||v->seq<=t->last_seq||
      !isfinite(v->price)||v->price<=0||!isfinite(v->qty)||v->qty<=0||
      !isfinite(v->fee)||v->fee<0||(v->side!=1&&(v->group>=3||v->side!=-1)))return false;
  if(!strcmp(v->kind,"entry")) {
    if(t->open)return false;
    t->entry=*v;t->open=true;t->last_seq=v->seq;
    t->stats[bucket(v->group,v->agent,v->reason)][v->agent].entries++;return true;
  }
  const NEvent *entry=&t->entry;
  if(!t->open||entry_seq!=entry->seq||entry->group!=v->group||entry->agent!=v->agent||entry->side!=v->side||
      entry->qty!=v->qty||strcmp(entry->symbol,v->symbol))return false;
  double gross=(v->price-entry->price)*v->qty*(v->group<3?1:100)*v->side,fees=entry->fee+v->fee;
  if(!isfinite(v->funding)||v->funding<0||!close_enough(gross-fees-v->funding,v->net))return false;
  NStats *s=&t->stats[bucket(entry->group,entry->agent,entry->reason)][v->agent];
  s->closed++;s->wins+=v->net>0;s->net+=v->net;s->gross+=gross;s->fees+=fees;s->funding+=v->funding;
  s->win_sum+=fmax(0,v->net);s->loss_sum+=fmax(0,-v->net);s->sum_sq+=v->net*v->net;
  t->open=false;t->last_seq=v->seq;return true;
}
void n_rule_stats(const NEngine *e,int group,int agent,const char *rule,NStats *s) {
  memset(s,0,sizeof(*s));
  if(group<0||group>=N_GROUPS)return;
  const NRuleTotals *t=N_TOTALS(e,group);
  if(t->ready&&agent>=0&&agent<2)*s=t->stats[bucket(group,agent,rule)][agent];
}
static bool valid_group(const NEngine *e,int group,const NRuleTotals *t) {
  const NPosition *p=&e->positions[group];
  if(!t->ready||t->last_seq>e->event_seq||t->open!=(p->qty>0))return false;
  if(t->open&&(t->entry.group!=group||(group<3?p->asset!=group:p->asset<5)||p->asset>=N_ASSETS||p->owner!=t->entry.agent||
      p->qty!=t->entry.qty||p->entry!=t->entry.price||p->entry_fee!=t->entry.fee||
      p->side!=t->entry.side||strcmp(e->assets[p->asset].symbol,t->entry.symbol)))return false;
  for(int a=0;a<2;a++) {
    NStats sum={0};const NStats *actual=&e->stats[group][a];
    for(int b=0;b<3;b++) {
      const NStats *s=&t->stats[b][a];sum.entries+=s->entries;sum.closed+=s->closed;sum.wins+=s->wins;
      sum.net+=s->net;sum.gross+=s->gross;sum.fees+=s->fees;sum.funding+=s->funding;
      sum.win_sum+=s->win_sum;sum.loss_sum+=s->loss_sum;
    }
    if(t->open&&t->entry.agent==a)sum.fees+=t->entry.fee;
    if(sum.entries!=actual->entries||sum.closed!=actual->closed||sum.wins!=actual->wins||
        !close_enough(sum.net,actual->net)||!close_enough(sum.gross,actual->gross)||
        !close_enough(sum.fees,actual->fees)||!close_enough(sum.funding,actual->funding)||
        !close_enough(sum.win_sum,actual->win_sum)||!close_enough(sum.loss_sum,actual->loss_sum))return false;
  }
  return true;
}
bool n_rule_totals_valid(const NEngine *e) {
  for(int g=0;g<N_GROUPS;g++)if(!valid_group(e,g,N_TOTALS(e,g)))return false;
  return true;
}
