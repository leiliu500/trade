#include "nova.h"
#include <curl/curl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void stop(int sig){(void)sig;atomic_store(&nr.stop,true);}
static int bench(void) {
  NEngine *e=malloc(sizeof(*e));if(!e)return 1;NConfig c;n_defaults(&c);n_init(e,&c,100000);
  uint64_t start=n_mono();
  for(unsigned k=0;k<1000000;k++){double p=100+(k%1000)*.001;n_quote(e,0,p,p+.001,100,100,100001+k,100001+k);}
  uint64_t elapsed=n_mono()-start;
  printf("{\"iterations\":1000000,\"mean_decision_ns\":%.1f,\"engine_mean_ns\":%.1f,\"max_ns\":%llu,\"scope\":\"in-memory quote, indicators, risk, local paper execution; excludes parsing, TLS, network, AI and broker fills\"}\n",
    elapsed/1e6,(double)e->decision_ns/e->ticks,(unsigned long long)e->decision_max_ns);
  free(e);return 0;
}
static int replay(const char *path) {
  FILE *f=fopen(path,"r");if(!f)return 1;NEngine *e=malloc(sizeof(*e));if(!e){fclose(f);return 1;}
  NConfig c;n_defaults(&c);n_init(e,&c,0);char *line=NULL;size_t cap=0;int rc=0;uint64_t previous=0;
  while(getline(&line,&cap,f)>0) {
    json_object *o=json_tokener_parse(line);uint64_t recv=(uint64_t)n_number(o,"recv_ms");
    if(!o||!recv||recv<previous){json_object_put(o);rc=1;break;}previous=recv;
    const char *kind=n_string(o,"kind");
    if(!strcmp(kind,"clock")) {
      e->market_open_ms=(uint64_t)n_number(o,"open_ms");e->market_close_ms=(uint64_t)n_number(o,"close_ms");e->calendar_checked_ms=recv;
    } else if(!strcmp(kind,"contract")) {
      NAsset a={.kind=OPTION,.group=(int)n_number(o,"group"),.direction=(int)n_number(o,"direction"),.strike=n_number(o,"strike"),.expiry_ms=(uint64_t)n_number(o,"expiry_ms")};
      snprintf(a.symbol,32,"%s",n_string(o,"symbol"));if(n_contract(e,&a)<0)rc=1;
    } else if(n_member(o,"data")) {
      json_object *data=n_member(o,"data");
      if(*n_string(data,"channel"))n_kraken_feed(e,data,recv);else n_feed(e,data,recv);
    } else rc=1;
    n_tick(e,recv);json_object_put(o);if(rc)break;
  }
  if(ferror(f))rc=1;
  json_object *out=n_json(e);json_object_object_add(out,"replay",json_object_new_string("Deterministic only; open positions marked at last bid, no synthetic final fill"));
  puts(json_object_to_json_string_ext(out,JSON_C_TO_STRING_PLAIN));json_object_put(out);free(line);free(e);fclose(f);return rc;
}
int main(int argc,char **argv) {
  if(argc==2&&!strcmp(argv[1],"bench"))return bench();
  if(argc==3&&!strcmp(argv[1],"replay"))return replay(argv[2]);
  bool resume=argc==2&&!strcmp(argv[1],"resume-paper");
  bool daily=argc==3&&!strcmp(argv[1],"daily-paper-risk");double daily_percent=0;
  if(daily){char *end;daily_percent=strtod(argv[2],&end);if(!*argv[2]||*end){fputs("Invalid daily risk percentage\n",stderr);return 2;}}
  if(!resume&&!daily&&(argc<2||strcmp(argv[1],"paper"))){fprintf(stderr,"Usage: nova paper [seconds] | resume-paper | daily-paper-risk percent | bench | replay file.jsonl. Broker live execution is not implemented.\n");return 2;}
  NConfig c;if(!n_config(&c)){fprintf(stderr,"Invalid NOVA configuration\n");return 2;}
  NEngine *e=malloc(sizeof(*e));if(!e)return 1;n_init(e,&c,n_wall());
  const char *key=getenv("ALPACA_API_KEY"),*secret=getenv("ALPACA_API_SECRET"),*ai=getenv("OPENAI_API_KEY");
  nr.credentials=key&&*key&&secret&&*secret;nr.ai_enabled=ai&&*ai;
  snprintf(nr.ai_status,128,"%s",nr.ai_enabled?"Waiting for asset warmup":"OPENAI_API_KEY not configured; deterministic agents active");
  if(!n_restore(e)){fprintf(stderr,"NOVA persistence startup failed (database, exclusive lock, checkpoint ABI or configuration mismatch). Existing history was not reset.\n");n_storage_finish();free(e);return 1;}
  if(daily) {
    bool ok=n_configure_daily_risk(e,daily_percent)&&n_save(e);
    if(ok)printf("{\"daily_risk_enabled\":true,\"drawdown_limit_pct\":%.6f,\"next_reset_ms\":%llu,\"event_seq\":%llu,\"halted\":%s}\n",
      n_drawdown_limit(e),(unsigned long long)e->daily_risk.next_reset_ms,(unsigned long long)e->event_seq,e->halted?"true":"false");
    else fputs("Daily paper risk configuration failed; percentage must be positive and at most 10, with healthy exclusive persistence.\n",stderr);
    n_storage_finish();free(e);return ok?0:1;
  }
  if(resume) {
    double previous_peak=e->peak;
    bool ok=n_resume_paper(e)&&n_save(e);
    if(ok)printf("{\"resumed\":true,\"event_seq\":%llu,\"cash\":%.10f,\"previous_risk_peak\":%.10f,\"risk_peak\":%.10f,\"historical_max_drawdown_pct\":%.10f,\"drawdown_limit_pct\":%.10f}\n",
      (unsigned long long)e->event_seq,e->cash,previous_peak,e->peak,e->max_dd,n_drawdown_limit(e));
    else fputs("Paper resume rejected or persistence failed; requires an exclusively locked, halted, flat account with healthy storage and positive cash.\n",stderr);
    n_storage_finish();free(e);return ok?0:1;
  }
  signal(SIGINT,stop);signal(SIGTERM,stop);signal(SIGPIPE,SIG_IGN);curl_global_init(CURL_GLOBAL_DEFAULT);
  n_publish(e);pthread_t threads[4];void *(*workers[])(void *)={n_storage_worker,n_http_worker,n_catalog_worker,n_ai_worker};
  unsigned count=0;for(;count<4;count++)if(pthread_create(&threads[count],NULL,workers[count],NULL))break;
  int rc=1;
  if(count==4){fprintf(stderr,"NOVA started: Kraken perpetual futures + Alpaca SPY/QQQ only; local paper execution; Alpaca credentials %s\n",nr.credentials?"configured":"missing");rc=n_stream(e,argc>2?(unsigned)strtoul(argv[2],NULL,10):0);}
  atomic_store(&nr.workers_stop,true);for(unsigned i=0;i<count;i++)pthread_join(threads[i],NULL);
  if(atomic_load(&nr.storage_failed))rc=1;
  n_storage_finish();curl_global_cleanup();free(e);return rc;
}
