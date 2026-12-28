#include "report.h"
#include <math.h>

enum { SL_POOL = 10, SL_SETS = 252, SL_PRICE = 1 };
typedef struct {
  int main[5], mega_number;
} SLOutcome;

/* The shared prize pools need the count at each tier, in prize order.
   Pascal's recurrence gives the main sets and the 42 non-winning choices. */
typedef struct {
  int64_t sets, total, count[9];
} SLDistribution;

static SLDistribution distribution(json_object *game) {
  int64_t choose[48][6] = {{0}};
  for (int n = 0; n <= 47; ++n) {
    choose[n][0] = 1;
    for (int k = 1; k <= 5 && k <= n; ++k)
      choose[n][k] = choose[n-1][k-1] + choose[n-1][k];
  }
  SLDistribution d = {.sets = choose[47][5], .total = 27*choose[47][5]};
  json_object *win = game ? json_object_new_array() : NULL;
  json_object *lose = game ? json_object_new_array() : NULL;
  int index = 0;
  int64_t wins = 0;
  for (int j = 5; j >= 0; --j) {
    int64_t hit = choose[5][j] * choose[42][5-j], miss = hit*26;
    d.count[index++] = hit;
    wins += hit;
    if (j >= 3) {
      d.count[index++] = miss;
      wins += miss;
    }
    if (game) {
      l_tier(win, j, true, hit, (double)d.total/hit, 0);
      l_tier(j >= 3 ? win : lose, j, false, miss, (double)d.total/miss, 0);
    }
  }
  if (game) {
    ADD(game, "tiers", win);
    ADD(game, "non_prize", lose);
    INT(game, "main_sets", d.sets);
    INT(game, "outcomes", d.total);
    INT(game, "winning_outcomes", wins);
    NUM(game, "entropy", log2(d.total));
    NUM(game, "any_one_in", (double)d.total/wins);
  }
  return d;
}

static json_object *model(int64_t jackpot, int64_t cash, int64_t sales) {
  (void)cash;
  SLDistribution d = distribution(NULL);
  json_object *o = json_object_new_object(), *pools = json_object_new_array();
  INT(o, "jackpot", jackpot);
  INT(o, "sales", sales);
  for (int t = 0; t < 9; ++t) {
    double lambda = (double)sales*d.count[t]/d.total;
    double share = sales ? -expm1(-lambda)/lambda : 1;
    json_object *row = json_object_new_object();
    INT(row, "count", d.count[t]);
    NUM(row, "lambda", lambda);
    NUM(row, "share", share);
    json_object_array_add(pools, row);
    /* Only the jackpot has a specified dollar pool. */
    if (t == 0) {
      double top = jackpot*share/d.total;
      NUM(o, "lambda", lambda);
      NUM(o, "share", share);
      NUM(o, "sole", exp(-lambda));
      NUM(o, "jackpot_ev", top);
      NUM(o, "expected_return", top);
      NUM(o, "net", top - SL_PRICE);
      BOOL(o, "jackpot_only", true);
      INT(o, "no_split_break_even", SL_PRICE*d.total);
      NUM(o, "jackpot_break_even", SL_PRICE*d.total/share);
      NUM(o, "break_even", SL_PRICE*d.total/share);
    }
  }
  ADD(o, "tier_shares", pools);
  return o;
}

/* Each mask represents a subset of the sorted pool. Clearing one set bit
   gives one of the five four-subsets covered by that candidate. */
static int wheel(int pool[SL_POOL], SLOutcome lines[SL_SETS], int *covered_fours) {
  int left = SL_POOL;
  for (int x = 47; x >= 32 && left; --x)
    if (x%5) pool[--left] = x;
  int masks[SL_SETS], n = 0;
  for (int a = 0; a < SL_POOL-4; ++a)
    for (int b = a+1; b < SL_POOL-3; ++b)
      for (int c = b+1; c < SL_POOL-2; ++c)
        for (int d = c+1; d < SL_POOL-1; ++d)
          for (int e = d+1; e < SL_POOL; ++e)
            masks[n++] = (1<<a) | (1<<b) | (1<<c) | (1<<d) | (1<<e);
  bool covered[1 << SL_POOL] = {false};
  int count = 0;
  *covered_fours = 0;
  for (;;) {
    int best = 0, score = 0;
    for (int i = 0; i < n; ++i) {
      int mask = masks[i], gain = 0;
      for (int bits = mask; bits; bits &= bits-1)
        gain += !covered[mask ^ (bits & -bits)];
      /* Masks were built in lexicographic order. Keep the first tie. */
      if (gain > score) {
        best = mask;
        score = gain;
      }
    }
    if (!score) return count;
    *covered_fours += score;
    int k = 0;
    for (int j = 0; j < SL_POOL; ++j) {
      if (!(best & (1<<j))) continue;
      covered[best ^ (1<<j)] = true;
      lines[count].main[k++] = pool[j];
    }
    lines[count].mega_number = 14 + count%14;
    ++count;
  }
}

static void describe(json_object *game, int date, const LLine *previous) {
  (void)date;
  (void)previous;
  SLDistribution d = distribution(game);
  STR(game, "method", "wheel-first-10-5-4");
  STR(game, "algorithm", "Wheel-first");
  SLOutcome selected[SL_SETS];
  int pool[SL_POOL], fours;
  int count = wheel(pool, selected, &fours);
  json_object *lines = json_object_new_array(), *rows = json_object_new_array();
  for (int i = 0; i < count; ++i) {
    l_ticket(lines, selected[i].main, selected[i].mega_number);
    json_object_array_add(rows, l_numbers(selected[i].main, 5));
  }
  ADD(game, "lines", lines);
  INT(game, "covered_fours", fours);
  INT(game, "set_cost", count * SL_PRICE);
  NUM(game, "set_one_in", (double)d.total/count);
  l_design(game, pool, SL_POOL, rows, count * SL_PRICE, 50, SL_SETS, (double)d.sets/SL_SETS);
}

const LGame superlotto_plus = {
  .id = "superlotto-plus", .name = "SuperLotto Plus", .label = "Mega Number",
  .feed_id = 8, .main = 47, .bonus = 27, .price = SL_PRICE,
  .days = (1 << 3) | (1 << 6), .close = 1185, .draw = 1197,
  .sales = 3000000,
  .example = {20261230, 20261226, {{8,12,21,24,46},4}, 8000000, 0},
  .describe = describe, .model = model
};
