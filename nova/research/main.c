#include "research.h"
#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define DATA "research-data"
#define STATUS "research-status"
#define REPORT STATUS "/report.json"

typedef struct {
  RBook *book;
  const RCosts *costs;
  json_object *session;
  bool ok;
} Job;

static void *collect(void *arg) {
  Job *j = arg;
  j->ok = r_collect(j->book,j->costs,j->session);
  return NULL;
}

static bool publish(const RRun *run) {
  json_object *report = r_report(run);
  const char *data = json_object_to_json_string_ext(report,JSON_C_TO_STRING_PLAIN);
  FILE *f = fopen(REPORT ".tmp","w");
  bool ok = f && data && strlen(data)<1000000 && fputs(data,f)>=0 && !fflush(f) && !fsync(fileno(f));
  if (f && fclose(f)) ok = false;
  json_object_put(report);
  return ok && !rename(REPORT ".tmp",REPORT);
}

static bool cycle(sqlite3 *db, RRun *previous) {
  RRun run = *previous;
  json_object *session = r_engine();
  if (!session || (!run.start && !r_baseline(&run,session,n_wall()))) {
    json_object_put(session);
    return false;
  }
  pthread_t workers[N_GROUPS];
  Job jobs[N_GROUPS];
  bool started[N_GROUPS];
  for (int i=0; i<N_GROUPS; ++i) {
    jobs[i] = (Job){&run.books[i],&run.costs,session,false};
    started[i] = pthread_create(&workers[i],NULL,collect,&jobs[i])==0;
  }
  for (int i=0; i<N_GROUPS; ++i)
    if (started[i]) pthread_join(workers[i],NULL);
  json_object_put(session);

  /* Wait for NOVA's periodic snapshot to cover all research observations. */
  uint64_t watermark = n_wall();
  bool matched = false;
  for (int attempt=0; attempt<8 && !matched; ++attempt) {
    json_object *after = r_engine();
    matched = n_number(after,"now_ms") >= watermark && r_baseline(&run,after,n_wall());
    json_object_put(after);
    if (!matched) usleep(250000);
  }
  if (!matched) return false;
  for (int i=0; i<N_GROUPS; ++i) {
    RBook *b = &run.books[i];
    if (!jobs[i].ok || (b->at && b->at!=previous->books[i].at &&
        (b->at<run.start || b->at>run.end || run.end-b->at>60000))) {
      if (previous->start) *b = previous->books[i];
      else r_init(b,i,run.costs.capital);
      r_skip(b,"Data unavailable or invalid · retrying",true);
    }
  }
  if (!r_save(db,&run)) return false;
  *previous = run;
  return publish(previous);
}

static bool directory(const char *path) {
  return !mkdir(path,0750) || errno==EEXIST;
}

static int worker(bool once) {
  if (!directory(DATA) || !directory(STATUS)) return 1;
  int lock = open(DATA "/writer.lock",O_WRONLY|O_CREAT,0600);
  if (lock < 0 || flock(lock,LOCK_EX|LOCK_NB)) {
    fprintf(stderr,"Research volume unavailable or already in use\n");
    return 1;
  }
  sqlite3 *db = NULL;
  RRun run = {0};
  if (sqlite3_open(DATA "/books.sqlite",&db)!=SQLITE_OK || !r_restore(db,&run)) {
    fprintf(stderr,"Could not restore the versioned research ledger\n");
    sqlite3_close(db);
    close(lock);
    return 1;
  }
  bool ok;
  do {
    uint64_t start = n_mono();
    ok = cycle(db,&run);
    if (!ok) fprintf(stderr,"Research cycle unavailable. Last report retained.\n");
    if (once) break;
    uint64_t elapsed = (n_mono()-start)/1000000000;
    sleep(elapsed<25 ? (unsigned)(30-elapsed) : 5);
  } while (true);
  sqlite3_close(db);
  close(lock);
  return !ok;
}

static int replay(const char *asset, const char *path) {
  int i=0;
  while (i<N_GROUPS && strcmp(asset,r_asset[i])) ++i;
  if (i==N_GROUPS) return 1;
  FILE *f = fopen(path,"r");
  if (!f) return 1;
  RBook b;
  RCosts c = {.capital=10000,.crypto_size=100,.fee=.0005,.slip=.0002,.option_fee=.10};
  r_init(&b,i,c.capital);
  char *line = NULL;
  size_t capacity = 0;
  bool ok = true;
  while (ok && getline(&line,&capacity,f)>=0) {
    json_object *o = json_tokener_parse(line);
    ok = o && r_replay_tick(&b,&c,o);
    json_object_put(o);
  }
  ok = ok && !ferror(f) && b.samples;
  free(line);
  fclose(f);
  if (!ok) {
    fprintf(stderr,"Invalid or incomplete replay at observation %llu\n",(unsigned long long)b.samples+1);
    return 1;
  }
  json_object *report = r_book_json(&b,&c);
  json_object_object_add(report,"source",json_object_new_string("offline replay"));
  puts(json_object_to_json_string_ext(report,JSON_C_TO_STRING_PRETTY));
  json_object_put(report);
  return 0;
}

int main(int argc, char **argv) {
  if (argc==2 && !strcmp(argv[1],"--health")) {
    json_object *o = json_object_from_file(REPORT);
    double end = r_number(o,"end"), now = (double)n_wall();
    json_object_put(o);
    return !(end<=now && now-end<150000);
  }
  if (argc==4 && !strcmp(argv[1],"--replay")) return replay(argv[2],argv[3]);
  if (argc>2 || (argc==2 && strcmp(argv[1],"--once"))) {
    fprintf(stderr,"Usage: nova-research [--once | --health | --replay ASSET FILE.jsonl]\n");
    return 1;
  }
  if (curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK) return 1;
  int result = worker(argc==2);
  curl_global_cleanup();
  return result;
}
