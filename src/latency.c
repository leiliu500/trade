#include "perp.h"
#include <stdlib.h>

void latency_record(LatencyStats *s,uint64_t ns,uint64_t observed_ms) {
    s->samples[s->next]=ns;s->next=(s->next+1)%LATENCY_WINDOW;
    if(s->used<LATENCY_WINDOW)s->used++;
    s->count++;s->last_ns=ns;s->observed_ms=observed_ms;
}
static int compare(const void *a,const void *b) {
    uint64_t x=*(const uint64_t *)a,y=*(const uint64_t *)b;return (x>y)-(x<y);
}
json_object *latency_json(const LatencyStats *s) {
    if(!s->used)return NULL;
    uint64_t sorted[LATENCY_WINDOW];double total=0;
    for(unsigned n=0;n<s->used;n++) {sorted[n]=s->samples[n];total+=(double)s->samples[n];}
    qsort(sorted,s->used,sizeof(*sorted),compare);
    json_object *o=json_object_new_object();
#define N(key,value) json_object_object_add(o,key,json_object_new_double((double)(value)/1e6))
    N("last_ms",s->last_ns);N("mean_ms",total/s->used);
    N("p50_ms",sorted[(s->used*50+99)/100-1]);N("p95_ms",sorted[(s->used*95+99)/100-1]);N("max_ms",sorted[s->used-1]);
#undef N
    json_object_object_add(o,"count",json_object_new_int64((int64_t)s->count));
    json_object_object_add(o,"window_count",json_object_new_int(s->used));
    json_object_object_add(o,"observed_ms",json_object_new_int64((int64_t)s->observed_ms));return o;
}
void latency_fill(EngineLatency *s,const Event *v,const Tick *t,uint64_t committed_ns,uint64_t durable_ns,uint64_t observed_ms) {
    if(!v->kind||v->decision_agent<AGENT_DETERMINISTIC||v->decision_agent>AGENT_AI)return;
    Agent agent=v->decision_agent;
    latency_record(&s->execution[agent],v->execution_ns,observed_ms);
    latency_record(&s->persistence[agent],durable_ns,observed_ms);
    if(t->received_ns&&committed_ns>=t->received_ns)latency_record(&s->trading[agent],committed_ns-t->received_ns,observed_ms);
    if(agent==AGENT_AI&&v->kind==1&&v->ai_input_ns&&committed_ns>=v->ai_input_ns)
        latency_record(&s->ai_signal_trading,committed_ns-v->ai_input_ns,observed_ms);
}
