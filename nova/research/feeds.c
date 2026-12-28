#include "research.h"
#include <curl/curl.h>
#include <ctype.h>
#include <stdlib.h>
#include <time.h>

#define FUTURES "https://futures.kraken.com/derivatives/api/v3/"
#define MARK "https://futures.kraken.com/api/charts/v1/mark/"
#define STATUS_KRAKEN "https://status.kraken.com/api/v2/components.json"
#define STATUS_SOL "https://status.solana.com/api/v2/status.json"

/* Missing numeric fields must not become observations of zero. */
double r_number(json_object *o, const char *key) {
  json_object *v = n_member(o,key);
  if (!json_object_is_type(v,json_type_double) && !json_object_is_type(v,json_type_int))
    return NAN;
  double n = json_object_get_double(v);
  return isfinite(n) ? n : NAN;
}

static bool flag(json_object *o, const char *key, bool expected) {
  json_object *v = n_member(o,key);
  return json_object_is_type(v,json_type_boolean) && !!json_object_get_boolean(v) == expected;
}

static size_t length(json_object *arr) {
  return json_object_is_type(arr,json_type_array) ? json_object_array_length(arr) : 0;
}

/* Public market and internal benchmark requests never carry Alpaca headers. */
typedef struct {char *data; size_t used;} Buffer;
static size_t receive(void *src, size_t size, size_t count, void *arg) {
  Buffer *buf = arg;
  if (!size || count > (8000000-buf->used)/size) return 0;
  size_t bytes = size*count;
  char *next = realloc(buf->data,buf->used+bytes+1);
  if (!next) return 0;
  buf->data = next;
  memcpy(next+buf->used,src,bytes);
  buf->used += bytes;
  next[buf->used] = 0;
  return bytes;
}

static json_object *read_json(const char *url) {
  CURL *curl = curl_easy_init();
  if (!curl) return NULL;
  Buffer buf = {0};
  curl_easy_setopt(curl,CURLOPT_URL,url);
  curl_easy_setopt(curl,CURLOPT_PROTOCOLS_STR,"http,https");
  curl_easy_setopt(curl,CURLOPT_NOSIGNAL,1L);
  curl_easy_setopt(curl,CURLOPT_TIMEOUT,10L);
  curl_easy_setopt(curl,CURLOPT_CONNECTTIMEOUT,5L);
  curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,receive);
  curl_easy_setopt(curl,CURLOPT_WRITEDATA,&buf);
  CURLcode rc = curl_easy_perform(curl);
  long status = 0;
  curl_easy_getinfo(curl,CURLINFO_RESPONSE_CODE,&status);
  curl_easy_cleanup(curl);
  json_object *o = rc == CURLE_OK && status == 200 && buf.data ? json_tokener_parse(buf.data) : NULL;
  free(buf.data);
  return o;
}

json_object *r_engine(void) {
  const char *base = getenv("NOVA_URL");
  char url[512];
  if (snprintf(url,sizeof(url),"%s/api/state",base ? base : "http://system:8080") >= (int)sizeof(url))
    return NULL;
  return read_json(url);
}

bool r_funding(RPerp *q, json_object *rates, uint64_t hour) {
  size_t n = length(rates);
  if (n < R_WINDOW) return false;
  for (int i=0; i<R_WINDOW; ++i) {
    json_object *row = json_object_array_get_idx(rates,n-R_WINDOW+i);
    RRate r = {n_timestamp(n_member(row,"timestamp")),r_number(row,"relativeFundingRate"),
               r_number(row,"fundingRate")};
    if (r.at != hour - (R_WINDOW-1-i)*R_HOUR || !isfinite(r.rate) || !isfinite(r.usd))
      return false;
    q->rates[i] = r;
  }
  return true;
}

static bool hourly(RPerp *q, const char *product, uint64_t hour) {
  char url[256];
  snprintf(url,sizeof(url),FUTURES "historical-funding-rates?symbol=%s",product);
  json_object *data = read_json(url);
  bool ok = !strcmp(n_string(data,"result"),"success") && r_funding(q,n_member(data,"rates"),hour);
  json_object_put(data);
  if (!ok) return false;
  snprintf(url,sizeof(url),MARK "%s/1h",product);
  data = read_json(url);
  json_object *bars = n_member(data,"candles");
  double marks[25] = {0}, sum = 0;
  for (size_t i=0; i<length(bars); ++i) {
    json_object *v = json_object_array_get_idx(bars,i);
    uint64_t ts = n_timestamp(n_member(v,"time"));
    if (ts >= hour || ts < hour-25*R_HOUR || ts%R_HOUR) continue;
    char *end;
    double price = strtod(n_string(v,"close"),&end);
    if (!*end && price > 0 && isfinite(price))
      marks[(hour-ts)/R_HOUR-1] = price;
  }
  json_object_put(data);
  for (int i=0; i<24; ++i) {
    if (!marks[i] || !marks[i+1]) return false;
    double change = log(marks[i]/marks[i+1]);
    sum += change*change;
  }
  q->sigma = sqrt(sum);
  return isfinite(q->sigma) && q->sigma > 0;
}

static bool sol_ok(void) {
  static uint64_t checked;
  static bool ok;
  uint64_t now = n_wall();
  if (now >= checked && now-checked < 120000) return ok;
  json_object *network = read_json(STATUS_SOL), *venue = read_json(STATUS_KRAKEN);
  json_object *list = n_member(venue,"components");
  int matches = 0;
  bool operational = false;
  for (size_t i=0; i<length(list); ++i) {
    json_object *item = json_object_array_get_idx(list,i);
    if (!strcmp(n_string(item,"name"),"Solana (SOL)")) {
      ++matches;
      operational = !strcmp(n_string(item,"status"),"operational");
    }
  }
  ok = matches == 1 && operational &&
       !strcmp(n_string(n_member(network,"status"),"indicator"),"none");
  checked = now;
  json_object_put(network);
  json_object_put(venue);
  return ok;
}

static bool perpetual(RBook *b, const RCosts *c) {
  static RPerp cache[3];
  uint64_t hour = n_wall()/R_HOUR*R_HOUR;
  const char *product = n_groups[b->asset];
  RPerp *stored = &cache[b->asset];
  if (stored->rates[R_WINDOW-1].at != hour) {
    RPerp fresh = {0};
    if (!hourly(&fresh,product,hour)) return false;
    *stored = fresh;
  }
  RPerp q = *stored;
  if (b->asset == SOL) q.network_ok = sol_ok();
  if (b->asset == ETH) {
    const char *path = getenv("ETH_RISK_FILE");
    q.risk = json_object_from_file(path ? path : "research-data/eth-risk.json");
  }
  char url[256];
  snprintf(url,sizeof(url),FUTURES "tickers/%s",product);
  json_object *data = read_json(url), *tick = n_member(data,"ticker");
  q.at = n_timestamp(n_member(data,"serverTime"));
  uint64_t now = n_wall(), last = n_timestamp(n_member(tick,"lastTime"));
  q.mark = r_number(tick,"markPrice");
  q.index = r_number(tick,"indexPrice");
  q.oi = r_number(tick,"openInterest");
  q.bid = r_number(tick,"bid");
  q.ask = r_number(tick,"ask");
  q.bs = r_number(tick,"bidSize");
  q.as = r_number(tick,"askSize");
  RRate r = q.rates[R_WINDOW-1];
  bool ok = !strcmp(n_string(data,"result"),"success") && !strcmp(n_string(tick,"symbol"),product)
    && flag(tick,"suspended",false) && flag(tick,"postOnly",false)
    && now+1000 >= q.at && q.at+15000 >= now && last <= q.at && q.at-last <= 300000
    && fabs(r_number(tick,"relativeFundingRate")-r.rate) <= 1e-12
    && fabs(r_number(tick,"fundingRate")-r.usd) <= 1e-9 && r_perp(b,c,&q);
  json_object_put(data);
  json_object_put(q.risk);
  return ok;
}

bool r_contract(const char *asset, const char *symbol, json_object *snapshot, ROption *out) {
  size_t root = strlen(asset);
  if (root != 3 || strlen(symbol) != root+15 || strncmp(symbol,asset,root)) return false;
  const char *code = symbol+root;
  for (int i=0; i<15; ++i)
    if (i == 6 ? (code[i] != 'P' && code[i] != 'C') : !isdigit((unsigned char)code[i])) return false;
  struct tm expiry = {0};
  int year, month, day;
  if (sscanf(code,"%2d%2d%2d",&year,&month,&day) != 3) return false;
  expiry.tm_year=100+year; expiry.tm_mon=month-1; expiry.tm_mday=day;
  time_t seconds = timegm(&expiry);
  if (seconds <= 0 || expiry.tm_mon != month-1 || expiry.tm_mday != day) return false;
  json_object *q = n_member(snapshot,"latestQuote"), *g = n_member(snapshot,"greeks");
  if (!q || !g) return false;
  *out = (ROption){.put=code[6]=='P', .strike=strtol(code+7,NULL,10)/1000.,
    .day=(uint64_t)seconds/86400, .at=n_timestamp(n_member(q,"t")),
    .bid=r_number(q,"bp"), .ask=r_number(q,"ap"), .bs=r_number(q,"bs"), .as=r_number(q,"as"),
    .iv=r_number(snapshot,"impliedVolatility"), .theta=r_number(g,"theta"),
    .delta=r_number(g,"delta"), .gamma=r_number(g,"gamma"), .vega=100*r_number(g,"vega")};
  memcpy(out->symbol,symbol,root+16);
  return out->at && out->iv > 0 && isfinite(out->delta) &&
         isfinite(out->theta) && isfinite(out->gamma) && isfinite(out->vega);
}

static bool append(RChain *chain, const char *asset, json_object *snapshots) {
  if (!json_object_is_type(snapshots,json_type_object)) return false;
  json_object_iter item;
  json_object_object_foreachC(snapshots,item) {
    if (chain->count >= R_MAX_QUOTES) return false;
    if (r_contract(asset,item.key,item.val,&chain->quotes[chain->count])) ++chain->count;
  }
  return true;
}

static void day_string(uint64_t ts, char out[16]) {
  time_t seconds = (time_t)(ts/1000);
  struct tm tm;
  gmtime_r(&seconds,&tm);
  strftime(out,16,"%Y-%m-%d",&tm);
}

static bool options(RBook *b, const RCosts *c, json_object *state) {
  if (!flag(state,"calendar_fresh",true)) {
    r_skip(b,"Session calendar unavailable",true);
    return true;
  }
  if (flag(state,"options_session_open",false)) {
    r_skip(b,"Options session closed",false);
    return true;
  }
  if (!getenv("ALPACA_API_KEY") || !*getenv("ALPACA_API_KEY") ||
      !getenv("ALPACA_API_SECRET") || !*getenv("ALPACA_API_SECRET")) {
    r_skip(b,"Waiting for Alpaca credentials",true);
    return true;
  }
  uint64_t open = (uint64_t)n_number(state,"market_open_ms");
  uint64_t close = (uint64_t)n_number(state,"market_close_ms"), now = n_wall();
  if (!open || now < open || now >= close) return false;
  char from[16], to[16], token[1024]="";
  day_string(now+R_DAY,from);
  day_string(now+28*R_DAY,to);
  RChain chain = {.quotes=calloc(R_MAX_QUOTES,sizeof(ROption))};
  if (!chain.quotes) return false;
  bool complete = false;
  for (int i=0; i<24; ++i) {
    char url[4096];
    char *page = curl_easy_escape(NULL,token,0);
    if (!page) break;
    snprintf(url,sizeof(url),"https://data.alpaca.markets/v1beta1/options/snapshots/%s?"
             "feed=indicative&limit=1000&expiration_date_gte=%s&expiration_date_lte=%s%s%s",
             r_asset[b->asset],from,to,*page?"&page_token=":"",page);
    curl_free(page);
    long status;
    json_object *data = n_get(url,&status);
    const char *next = n_string(data,"next_page_token");
    bool ok = append(&chain,r_asset[b->asset],n_member(data,"snapshots")) && strlen(next)<sizeof(token);
    if (ok) snprintf(token,sizeof(token),"%s",next);
    json_object_put(data);
    if (!ok) break;
    if (!*token) { complete = true; break; }
  }
  chain.at = n_wall();
  chain.entry_ok = open+900000 <= chain.at && chain.at+1800000 < close;
  bool ok = complete && chain.at < close;
  if (ok && !chain.count) r_skip(b,"Indicative chain has no usable IV and Greeks",true);
  else if (ok) ok = r_options(b,c,&chain);
  free(chain.quotes);
  return ok;
}

bool r_collect(RBook *b, const RCosts *c, json_object *session) {
  return b->asset < SPY ? perpetual(b,c) : options(b,c,session);
}

/* Replay uses the same decision functions, no network and no forward ledger. */
bool r_replay_tick(RBook *b, const RCosts *c, json_object *o) {
  if (strcmp(n_string(o,"asset"),r_asset[b->asset])) return false;
  uint64_t at = n_timestamp(n_member(o,"at"));
  if (!at) return false;
  if (b->asset < SPY) {
    RPerp q = {.at=at, .mark=r_number(o,"mark"), .index=r_number(o,"index"),
      .bid=r_number(o,"bid"), .ask=r_number(o,"ask"), .bs=r_number(o,"bidSize"),
      .as=r_number(o,"askSize"), .oi=r_number(o,"openInterest"), .sigma=r_number(o,"sigma"),
      .risk=n_member(o,"risk"), .network_ok=flag(o,"network_ok",true)};
    return r_funding(&q,n_member(o,"rates"),at/R_HOUR*R_HOUR) && r_perp(b,c,&q);
  }
  RChain chain = {.at=at, .entry_ok=flag(o,"entry_ok",true), .quotes=calloc(R_MAX_QUOTES,sizeof(ROption))};
  bool ok = chain.quotes && append(&chain,r_asset[b->asset],n_member(o,"snapshots"))
            && r_options(b,c,&chain);
  free(chain.quotes);
  return ok;
}
