#include "report.h"
#include <math.h>

enum { PB_LINES = 10, PB_PRICE = 2, PB_PERIOD = 69 * 26 };
typedef struct {
  int white[5], red;
} PBOutcome;

static const int64_t main_sets = INT64_C(69)*68*67*66*65/120;

/* Walk C(5,j) C(64,5-j) from five hits down to zero. Dropping one
   match multiplies the count by j/(6-j) and (64-(5-j))/(6-j). */
static int64_t national_schedule(json_object *game) {
  static const int red[6] = {4,4,7,100,50000,0};
  static const int white_only[6] = {0,0,0,7,100,1000000};
  int64_t n = 26*main_sets, ways = 1, wins = 0, value = 0;
  json_object *tiers = game ? json_object_new_array() : NULL;
  json_object *misses = game ? json_object_new_array() : NULL;
  for (int j = 5; j >= 0; --j) {
    int64_t miss = 25*ways;
    wins += ways + (j >= 3 ? miss : 0);
    value += ways*red[j] + miss*white_only[j];
    if (game) {
      l_tier(tiers, j, true, ways, (double)n/ways, red[j]);
      l_tier(j >= 3 ? tiers : misses, j, false, miss, (double)n/miss, white_only[j]);
    }
    ways = ways*j*(59+j)/((6-j)*(6-j));
  }
  if (game) {
    ADD(game, "tiers", tiers);
    ADD(game, "non_prize", misses);
    INT(game, "main_sets", main_sets);
    INT(game, "outcomes", n);
    NUM(game, "entropy", log2(n));
    INT(game, "winning_outcomes", wins);
    NUM(game, "any_one_in", (double)n/wins);
    INT(game, "base_numerator", value);
    INT(game, "four_prize_ratio", red[4]/white_only[4]);
  }
  return value;
}

static json_object *model(int64_t jackpot, int64_t cash, int64_t sales) {
  const int64_t n = 26*main_sets;
  double lower = (double)national_schedule(NULL)/n;
  double lambda = (double)sales/n, share = sales ? -expm1(-lambda)/lambda : 1;
  double top = jackpot*share/n;
  json_object *o = json_object_new_object();
  INT(o, "jackpot", jackpot);
  INT(o, "sales", sales);
  NUM(o, "lambda", lambda);
  NUM(o, "share", share);
  NUM(o, "sole", exp(-lambda));
  NUM(o, "jackpot_ev", top);
  if (cash > 0) {
    INT(o, "cash", cash);
    NUM(o, "cash_jackpot_ev", cash*share/n);
    NUM(o, "cash_return", cash*share/n + lower);
  }
  NUM(o, "base_lower", lower);
  NUM(o, "lower", lower);
  NUM(o, "expected_return", top + lower);
  NUM(o, "net", top + lower - PB_PRICE);
  BOOL(o, "jackpot_only", false);
  INT(o, "no_split_break_even", PB_PRICE*n);
  NUM(o, "jackpot_break_even", PB_PRICE*n/share);
  NUM(o, "break_even", (PB_PRICE-lower)*n/share);
  return o;
}

static PBOutcome kronecker(int k) {
  const int a[5] = {17,29,41,53,61}, b[5] = {3,11,7,19,13};
  PBOutcome line = {.red = 1 + (11*(k%26) + 5)%26};
  for (int j = 0; j < 5; ++j) {
    int x = 1 + ((k%69)*a[j] + b[j])%69, i = j;
    while (i && line.white[i-1] > x) {
      line.white[i] = line.white[i-1];
      --i;
    }
    line.white[i] = x;
  }
  return line;
}

static bool same(const PBOutcome *line, const int white[5], int red) {
  if (line->red != red) return false;
  for (int i = 0; i < 5; ++i)
    if (line->white[i] != white[i]) return false;
  return true;
}

static bool accept(const PBOutcome *line, const LLine *prev, const PBOutcome accepted[], int size) {
  const int *w = line->white;
  if (w[2] < 32 || line->red < 14) return false;
  bool progression = true;
  int sum = w[0];
  for (int i = 1; i < 5; ++i) {
    if (w[i] == w[i-1]) return false;
    if (w[i]-w[i-1] != w[1]-w[0]) progression = false;
    sum += w[i];
  }
  if (progression || sum < 120 || sum > 240) return false;
  if (same(line, prev->main, prev->bonus)) return false;
  for (int i = 0; i < size; ++i)
    if (same(line, accepted[i].white, accepted[i].red)) return false;
  return true;
}

/* Appendix B. This optional wheel does not generate the ten lines. */
static const int pool[] = {32,38,43,47,51,55,59,64,68};
static const int wheel[][5] = {
    {32,38,43,47,51}, {32,38,43,55,59}, {32,38,43,64,68}, {32,38,47,55,64},
    {32,38,47,59,68}, {32,38,51,55,68}, {32,38,51,59,64}, {32,43,47,55,68},
    {32,43,47,59,64}, {32,43,51,55,64}, {32,43,51,59,68}, {32,47,51,55,59},
    {32,47,51,64,68}, {32,55,59,64,68}, {38,43,47,51,55}, {38,43,47,51,59},
    {38,43,47,51,64}, {38,43,47,51,68}, {38,43,55,59,64}, {38,43,55,59,68},
    {38,47,55,64,68}, {38,51,59,64,68}, {43,47,59,64,68}, {43,51,55,64,68},
    {47,51,55,59,64}, {47,51,55,59,68}, {38,43,47,55,59}, {38,43,51,55,59},
    {32,38,47,59,64}, {32,38,51,55,64}, {32,43,47,55,64}, {32,43,51,59,64}
};

static void describe(json_object *game, int date, const LLine *previous) {
  national_schedule(game);
  STR(game, "method", "kronecker-69-26");
  STR(game, "algorithm", "Modular Kronecker");
  INT(game, "start_index", date);
  INT(game, "period", PB_PERIOD);
  PBOutcome accepted[PB_LINES];
  int indices[PB_LINES], count = 0, examined = 0;
  json_object *lines = json_object_new_array();
  /* k is an integer, even when incrementing it crosses a month boundary.
     The coordinates repeat together after lcm(69,26) steps. */
  while (previous && examined < PB_PERIOD && count < PB_LINES) {
    int k = date + examined++;
    PBOutcome line = kronecker(k);
    if (!accept(&line, previous, accepted, count)) continue;
    indices[count] = k;
    accepted[count++] = line;
    l_ticket(lines, line.white, line.red);
  }
  ADD(game, "lines", lines);
  ADD(game, "indices", l_numbers(indices, count));
  INT(game, "examined", examined);
  INT(game, "set_cost", count * PB_PRICE);
  if (count) NUM(game, "set_one_in", (double)main_sets*26/count);
  json_object *rows = json_object_new_array();
  const int size = sizeof wheel / sizeof *wheel;
  for (int i = 0; i < size; ++i) json_object_array_add(rows, l_numbers(wheel[i], 5));
  const int pool_sets = 9*8*7*6*5/120;
  l_design(game, pool, 9, rows, size * PB_PRICE, 26, pool_sets, (double)main_sets/pool_sets);
}

const LGame powerball = {
  .id = "powerball", .name = "Powerball", .label = "Powerball",
  .feed_id = 12, .main = 69, .bonus = 26, .price = PB_PRICE,
  .days = (1 << 1) | (1 << 3) | (1 << 6), .close = 1140, .draw = 1199,
  .sales = 12000000,
  .example = {20261228, 20261226, {{27,40,52,65,66},3}, 128000000, 53800000},
  .describe = describe, .model = model
};
