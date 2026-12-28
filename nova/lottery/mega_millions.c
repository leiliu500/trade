#include "report.h"
#include <limits.h>
#include <math.h>
#include <pthread.h>

enum { MM_LINES = 10, MM_PRICE = 5 };
typedef struct {
  int main[5], mega_ball;
} MMOutcome;

static int64_t choose(int n, int k) {
  int64_t value = 1;
  for (int i = 1; i <= k; ++i) value = value * (n+1-i) / i;
  return value;
}

/* A Mega Ball miss has 23 realizations. Only the last three misses lose.
   The returned numerator omits the jackpot and precedes the multiplier. */
static int64_t distribution(json_object *game) {
  static const int base[6][2] = {
    {0,5}, {0,7}, {0,10}, {10,200}, {500,10000}, {1000000,0}
  };
  int64_t main_sets = choose(70, 5), n = main_sets * 24;
  int64_t winners = 0, numerator = 0;
  json_object *win = game ? json_object_new_array() : NULL;
  json_object *lose = game ? json_object_new_array() : NULL;
  for (int j = 5; j >= 0; --j) {
    int64_t sets = choose(5, j) * choose(65, 5-j);
    for (int hit = 1; hit >= 0; --hit) {
      int64_t count = hit ? sets : 23 * sets;
      bool pays = hit || j >= 3;
      if (pays) winners += count;
      numerator += base[j][hit] * count;
      if (game) l_tier(pays ? win : lose, j, hit, count, (double)n/count, base[j][hit]);
    }
  }
  if (game) {
    ADD(game, "tiers", win);
    ADD(game, "non_prize", lose);
    INT(game, "main_sets", main_sets);
    INT(game, "outcomes", n);
    NUM(game, "entropy", log2(n));
    INT(game, "winning_outcomes", winners);
    NUM(game, "any_one_in", (double)n/winners);
    INT(game, "base_numerator", numerator);
  }
  return numerator;
}

static json_object *model(int64_t jackpot, int64_t cash, int64_t sales) {
  const int64_t n = choose(70, 5) * 24;
  const double base = (double)distribution(NULL)/n;
  /* Outward bounds in parts per thousand, from the study's rounded odds. */
  const double low = (2*469 + 3*312 + 4*125 + 5*62 + 10*31)/1000.;
  const double high = (2*470 + 3*313 + 4*126 + 5*63 + 10*32)/1000.;
  const double multiplier = 2/2.13 + 3/3.20 + 4./8 + 5./16 + 10./32;
  double lambda = (double)sales/n, share = sales ? -expm1(-lambda)/lambda : 1;
  double top = jackpot*share/n, lower = base*multiplier;
  json_object *o = json_object_new_object();
  INT(o, "jackpot", jackpot);
  INT(o, "sales", sales);
  NUM(o, "lambda", lambda);
  NUM(o, "sole", exp(-lambda));
  NUM(o, "share", share);
  NUM(o, "jackpot_ev", top);
  if (cash > 0) {
    INT(o, "cash", cash);
    NUM(o, "cash_jackpot_ev", cash*share/n);
    NUM(o, "cash_return", cash*share/n + lower);
  }
  NUM(o, "multiplier_min", low);
  NUM(o, "multiplier_max", high);
  NUM(o, "multiplier", multiplier);
  NUM(o, "base_lower", base);
  NUM(o, "lower_min", base*low);
  NUM(o, "lower_max", base*high);
  NUM(o, "lower", lower);
  NUM(o, "no_split_upper", (double)jackpot/n + base*high);
  NUM(o, "base_return", top + base);
  NUM(o, "expected_return", top + lower);
  NUM(o, "net", top + lower - MM_PRICE);
  BOOL(o, "jackpot_only", false);
  INT(o, "no_split_break_even", MM_PRICE*n);
  NUM(o, "jackpot_break_even", MM_PRICE*n/share);
  NUM(o, "base_break_even", (MM_PRICE-base)*n/share);
  NUM(o, "break_even", (MM_PRICE-lower)*n/share);
  return o;
}

/* The field never changes. Publish the completed selection once, even when
   multiple dashboard clients request their first report concurrently. */
static pthread_once_t once = PTHREAD_ONCE_INIT;
static MMOutcome chosen[MM_LINES];
static int candidates;

static bool all_fours_new(const int main[5], int used) {
  for (int i = 0; i < used; ++i) {
    int common = 0;
    for (int a = 0, b = 0; a < 5 && b < 5;) {
      int diff = main[a] - chosen[i].main[b];
      if (!diff && ++common == 4) return false;
      if (diff <= 0) ++a;
      if (diff >= 0) ++b;
    }
  }
  return true;
}

static void greedy_max_cover(void) {
  int freq[71] = {0};
  for (int i = 0; i < MM_LINES; ++i) {
    int best = INT_MAX;
    /* A gap of two excludes neighbours. Iteration order breaks ties. */
    for (int a = 32; a <= 40; ++a)
      for (int b = a+2; b <= 64; ++b)
        for (int c = b+2; c <= 66; ++c)
          for (int d = c+2; d <= 68; ++d)
            for (int e = d+2 > a+30 ? d+2 : a+30; e <= 70; ++e) {
              if (i == 0) ++candidates;
              /* Sum of intersections equals sum of prior appearances. */
              int overlap = freq[a] + freq[b] + freq[c] + freq[d] + freq[e];
              if (overlap >= best) continue;
              MMOutcome next = {{a,b,c,d,e}, 13 + (7*i+5)%12};
              if (!all_fours_new(next.main, i)) continue;
              best = overlap;
              chosen[i] = next;
            }
    for (int j = 0; j < 5; ++j) ++freq[chosen[i].main[j]];
  }
}

/* Appendix A is a separate, mains-only design. */
static const int pool[] = {33,39,44,47,52,56,60,64,67,70};
static const int wheel[][5] = {
    {33,39,44,47,52}, {33,39,44,56,60}, {33,39,44,64,67}, {33,39,47,56,64},
    {33,39,47,60,67}, {33,39,52,56,67}, {33,39,52,60,64}, {33,44,47,56,67},
    {33,44,47,60,64}, {33,44,52,56,64}, {33,44,52,60,67}, {33,47,52,56,60},
    {33,47,52,64,67}, {33,56,60,64,67}, {39,44,47,56,70}, {39,44,52,60,70},
    {39,47,52,64,70}, {39,56,60,64,70}, {44,47,52,67,70}, {44,56,60,67,70},
    {47,56,64,67,70}, {52,60,64,67,70}, {33,39,44,64,70}, {33,39,47,60,70},
    {33,39,52,56,70}, {39,44,47,60,64}, {39,44,52,56,64}, {39,47,52,56,60},
    {44,47,52,56,60}, {44,47,60,64,67}, {44,47,60,64,70}, {44,52,56,64,67},
    {44,52,56,64,70}, {47,52,56,60,64}, {47,52,56,60,67}, {47,52,56,60,70},
    {33,39,44,67,70}, {33,44,47,52,70}, {33,44,56,60,70}, {33,47,56,64,70},
    {33,47,60,67,70}, {33,52,56,67,70}, {33,52,60,64,70}, {39,44,47,52,67},
    {39,44,56,60,67}, {39,47,56,64,67}, {39,52,60,64,67}, {33,39,64,67,70},
    {39,47,52,67,70}, {39,56,60,67,70}, {44,47,52,56,64}, {44,52,56,60,64},
    {33,44,64,67,70}
};

static void describe(json_object *game, int date, const LLine *previous) {
  (void)date;
  (void)previous;
  pthread_once(&once, greedy_max_cover);
  distribution(game);
  STR(game, "method", "greedy-max-cover-4h");
  STR(game, "algorithm", "GreedyMaxCover4-H");
  INT(game, "candidates", candidates);
  INT(game, "high_sets", choose(39, 5));
  INT(game, "covered_fours", MM_LINES * 5);
  json_object *lines = json_object_new_array();
  for (int i = 0; i < MM_LINES; ++i) l_ticket(lines, chosen[i].main, chosen[i].mega_ball);
  ADD(game, "lines", lines);
  INT(game, "set_cost", MM_LINES * MM_PRICE);
  NUM(game, "set_one_in", (double)choose(70, 5)*24/MM_LINES);
  json_object *rows = json_object_new_array();
  const int size = sizeof wheel / sizeof *wheel;
  for (int i = 0; i < size; ++i) json_object_array_add(rows, l_numbers(wheel[i], 5));
  l_design(game, pool, 10, rows, size * MM_PRICE, 50, choose(10, 5),
           (double)choose(70, 5)/choose(10, 5));
}

const LGame mega_millions = {
  .id = "mega-millions", .name = "Mega Millions", .label = "Mega Ball",
  .feed_id = 15, .main = 70, .bonus = 24, .price = MM_PRICE,
  .days = (1 << 2) | (1 << 5), .close = 1185, .draw = 1200,
  .sales = 6000000,
  .example = {20261229, 20261225, {{3,18,30,42,65},6}, 100000000, 41700000},
  .describe = describe, .model = model
};
