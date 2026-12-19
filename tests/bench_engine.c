#include "engine.h"
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#define N 200000
static uint64_t samples[N];
static uint64_t pipeline[N];
static uint64_t ns(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;}
static int compare(const void *a,const void *b){uint64_t x=*(const uint64_t*)a,y=*(const uint64_t*)b;return (x>y)-(x<y);}
int main(void) {
    Engine e;Config c=config_default();c.decision_ms=1;c.fee_bps=2;engine_init(&e,c);e.connected=e.exchange_online=true;
    uint64_t sum=0,pipeline_sum=0;
    for(int n=0;n<N+1000;n++) {
        int64_t t=1700000000000LL+n;
        Quote quotes[ASSETS];double phase=fmod(n/1000.0,80),trend=phase<60?phase:60-(phase-60)*3;
        for(int i=0;i<ASSETS;i++) {
            double p=(i?3000:90000)*exp(.0008*trend);
            quotes[i]=(Quote){p-0.1,p+0.1,20,10,t};
        }
        uint64_t pipeline_start=ns();
        for(int i=0;i<ASSETS;i++){engine_quote(&e,i,quotes[i]);engine_trade(&e,i,.01,phase<60);}
        uint64_t begin=ns();engine_step(&e,t);uint64_t end=ns(),elapsed=end-begin;
        if(n>=1000){samples[n-1000]=elapsed;sum+=elapsed;pipeline[n-1000]=end-pipeline_start;pipeline_sum+=end-pipeline_start;}
    }
    qsort(samples,N,sizeof(*samples),compare);
    printf("engine_step only; 2 assets; %d iterations; %llu fills; state %zu bytes\n",N,(unsigned long long)e.fill_seq,sizeof(Engine));
    printf("mean %.3f us | p50 %.3f us | p95 %.3f us | p99 %.3f us | max %.3f us\n",(double)sum/N/1000,samples[N/2]/1000.0,samples[N*95/100]/1000.0,samples[N*99/100]/1000.0,samples[N-1]/1000.0);
    qsort(pipeline,N,sizeof(*pipeline),compare);
    printf("Quotes + trades + decision for both assets: mean %.3f us | p50 %.3f us | p95 %.3f us | p99 %.3f us | max %.3f us\n",(double)pipeline_sum/N/1000,pipeline[N/2]/1000.0,pipeline[N*95/100]/1000.0,pipeline[N*99/100]/1000.0,pipeline[N-1]/1000.0);
    puts("Decision-only timing excludes event ingestion. Both timings exclude network, JSON/TLS parsing, scheduling, snapshot copies and persistence; not an end-to-end latency guarantee.");
}
