#include "perp.h"
#include <math.h>

/* One request in flight. The event schedule allows at most 8 starts in any 60s. */
int ai_schedule_due(const Config *c,const AISchedule *s,const Features *f,int position,uint64_t now) {
    if(!s->last_ns)return 1;
    uint64_t elapsed=now-s->last_ns;
    if(!c->ai_event_driven)return elapsed>=(uint64_t)c->ai_interval_ms*NS_MS?1:0;
    if(elapsed<UINT64_C(5000)*NS_MS)return 0;
    unsigned recent=0;
    for(unsigned n=0;n<s->used;n++)if(now-s->starts[n]<UINT64_C(60000)*NS_MS)recent++;
    if(recent>=8)return 0;
    bool changed=(s->features.pulse*f->pulse<0&&fabs(f->pulse)>=.35)||
        fabs(f->pulse-s->features.pulse)>=.35||fabs(f->recoil-s->features.recoil)>=.35||
        fabs(f->pressure-s->features.pressure)>=.4||(s->position!=0&&position==0);
    if(changed)return 2;
    return elapsed>=(uint64_t)c->ai_interval_ms*NS_MS?1:0;
}
void ai_schedule_started(AISchedule *s,const Features *f,int position,uint64_t now) {
    s->last_ns=now;s->features=*f;s->position=position;
    s->starts[s->next]=now;s->next=(s->next+1)%8;if(s->used<8)s->used++;
}
