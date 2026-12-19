#include "app.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static void message(App *a,const char *s){assert(feed_message(a,s,strlen(s)));}
int main(void) {
    App *a=calloc(1,sizeof(*a));assert(a);engine_init(&a->engine,config_default());
    char stamp[64];time_t now=time(NULL);struct tm tm;gmtime_r(&now,&tm);strftime(stamp,sizeof(stamp),"%Y-%m-%dT%H:%M:%SZ",&tm);
    char msg[2048];
    snprintf(msg,sizeof(msg),"{\"channel\":\"ticker\",\"type\":\"update\",\"data\":[{\"symbol\":\"BTC/USD\",\"bid\":100,\"ask\":101,\"bid_qty\":2,\"ask_qty\":3,\"timestamp\":\"%s\"}]}",stamp);
    message(a,msg);assert(a->engine.markets[0].quote.bid==100);
    message(a,"{\"channel\":\"ticker\",\"data\":[{\"symbol\":\"BTC/USD\",\"bid\":\"oops\"}]}");assert(a->engine.markets[0].quote.bid==100);
    snprintf(msg,sizeof(msg),"{\"channel\":\"trade\",\"type\":\"update\",\"data\":[{\"symbol\":\"ETH/USD\",\"qty\":2,\"side\":\"buy\",\"trade_id\":10,\"timestamp\":\"%s\"}]}",stamp);
    message(a,msg);message(a,msg);assert(a->engine.markets[1].buy_volume==2);
    message(a,"{\"channel\":\"trade\",\"type\":\"update\",\"data\":[{\"symbol\":\"ETH/USD\",\"qty\":2,\"side\":\"buy\",\"trade_id\":11,\"timestamp\":\"2000-01-01T00:00:00Z\"}]}");
    assert(a->engine.markets[1].buy_volume==2);
    message(a,"{\"channel\":\"status\",\"data\":[{\"system\":\"online\"}]}");assert(a->engine.exchange_online);
    message(a,"{\"channel\":\"status\",\"data\":[{\"system\":\"maintenance\"}]}");assert(!a->engine.exchange_online);
    message(a,"{\"channel\":\"status\",\"data\":123}");
    assert(!feed_message(a,"{bad",4));assert(!feed_message(a,"",0));
    message(a,"{\"channel\":\"trade\",\"type\":\"snapshot\",\"data\":[{}]}");
    const char *error="{\"method\":\"subscribe\",\"success\":false,\"error\":\"invalid pair\"}";
    assert(!feed_message(a,error,strlen(error)));
    free(a);puts("PASS: Kraken v2 quotes, timestamps, deduplication, malformed messages, status, subscription errors");
}
