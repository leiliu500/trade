#include "lottery.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define GET(o,k) json_object_object_get(o,k)
#define NUM(o,k) json_object_get_double(GET(o,k))
#define INT(o,k) json_object_get_int64(GET(o,k))
#define AT(a,i) json_object_array_get_idx(a,i)

#define LEN(a) ((int)json_object_array_length(a))
#define VAL(a,i) json_object_get_int(AT(a,i))

/* Sections I.4, II.4 and III.4, in construction order. */
static const int mm[][6] = {
    {32,34,36,38,62,18}, {33,35,37,39,63,13}, {40,42,44,46,70,20},
    {32,41,43,45,64,15}, {33,47,49,51,65,22}, {34,48,50,52,66,17},
    {35,53,55,57,67,24}, {36,54,56,58,68,19}, {37,39,59,61,69,14},
    {38,40,42,60,68,21}
};
static const int pb[][6] = {
    {2,32,33,52,56,26}, {11,28,51,61,69,18}, {16,29,41,53,69,14},
    {7,14,37,42,48,20}, {2,21,35,64,65,23}, {10,29,33,48,55,19},
    {1,39,61,63,68,15}, {3,27,44,52,64,14}, {20,37,42,55,57,24},
    {12,25,41,42,67,16}
};
static const int indices[] = {20261244,20261248,20261250,20261260,20261265,20261267,20261269,20261276,20261284,20261288};
static const int sl[][6] = {
    {36,37,38,39,41,14}, {36,37,38,42,43,15}, {36,37,38,44,46,16},
    {36,37,39,42,44,17}, {36,37,39,43,46,18}, {36,37,41,42,46,19},
    {36,37,41,43,44,20}, {36,38,39,42,46,21}, {36,38,39,43,44,22},
    {36,38,41,42,44,23}, {36,38,41,43,46,24}, {36,39,41,42,43,25},
    {36,39,41,44,46,26}, {36,42,43,44,46,27}, {37,38,39,42,47,14},
    {37,38,41,43,47,15}, {37,39,41,44,47,16}, {37,42,43,44,47,17},
    {38,39,41,46,47,18}, {38,42,43,46,47,19}, {39,42,44,46,47,20},
    {41,43,44,46,47,21}, {36,37,38,44,47,22}, {36,37,39,43,47,23},
    {36,37,41,42,47,24}, {37,38,39,43,44,25}, {37,38,41,42,44,26},
    {37,39,41,42,43,27}, {38,39,41,42,43,14}, {38,39,43,44,46,15},
    {38,39,43,44,47,16}, {38,41,42,44,46,17}, {38,41,42,44,47,18},
    {39,41,42,43,44,19}, {39,41,42,43,46,20}, {39,41,42,43,47,21},
    {36,37,38,46,47,22}, {36,38,39,41,47,23}, {36,38,42,43,47,24},
    {36,39,42,44,47,25}, {36,39,43,46,47,26}, {36,41,42,46,47,27},
    {36,41,43,44,47,14}, {37,38,39,41,46,15}, {37,38,42,43,46,16},
    {37,39,42,44,46,17}, {37,41,43,44,46,18}, {36,37,44,46,47,19},
    {37,39,41,46,47,20}, {37,42,43,46,47,21}, {38,39,41,42,44,22},
    {38,41,42,43,44,23}, {36,38,44,46,47,24}
};
static const int pools[][10] = {
  {33,39,44,47,52,56,60,64,67,70},
  {32,38,43,47,51,55,59,64,68},
  {36,37,38,39,41,42,43,44,46,47}
};

/* Appendices A and B, in order. Each bit is a position in the sorted pool. */
static const unsigned wheels[2][53] = {
    {
        31, 103, 391, 171, 331, 307, 211, 301, 205, 181, 341, 121, 409, 481, 558,
        598, 666, 738, 796, 868, 936, 976, 647, 587, 563, 206, 182, 122, 124, 460,
        716, 436, 692, 248, 376, 632, 775, 541, 613, 681, 841, 817, 721, 286, 358,
        426, 466, 899, 794, 866, 188, 244, 901,
    },
    {
        31, 103, 391, 171, 331, 307, 211, 301, 205, 181, 341, 121, 409, 481, 62,
        94, 158, 286, 230, 358, 426, 466, 460, 436, 248, 376, 110, 118, 203, 179,
        173, 213,
    },
};

static void picks(int game, json_object *g) {
  const int (*expected)[6] = game == 0 ? mm : game == 1 ? pb : sl;
  json_object *lines = GET(g,"lines");
  int count = game == 2 ? 53 : 10;
  assert(LEN(lines) == count);
  assert(INT(g,"set_cost") == count*l_games[game]->price);
  assert(NUM(g,"set_one_in") == (double)INT(g,"outcomes")/count);
  for (int i = 0; i < count; ++i) {
    json_object *line = AT(lines,i);
    assert(LEN(line) == 6);
    for (int j = 0; j < 6; ++j) assert(VAL(line,j) == expected[i][j]);
    for (int j = 0; j < i; ++j) assert(!json_object_equal(line, AT(lines,j)));
    if (game == 0) {
      assert(INT(g,"candidates") == 145002 && INT(g,"high_sets") == 575757);
      assert(INT(g,"covered_fours") == 50);
      assert(VAL(line,0) >= 32 && VAL(line,4) - VAL(line,0) >= 30);
      for (int j = 1; j < 5; ++j) assert(VAL(line,j) - VAL(line,j-1) >= 2);
      assert(VAL(line,5) == 13 + (7*i+5)%12);
      for (int j = 0; j < i; ++j) {
        int common = 0;
        for (int k = 0; k < 5; ++k)
          for (int l = 0; l < 5; ++l) common += VAL(line,k) == VAL(AT(lines,j),l);
        assert(common < 4);
      }
    } else if (game == 1) {
      assert(INT(g,"examined") == 61 && VAL(GET(g,"indices"),i) == indices[i]);
    } else {
      assert(INT(g,"covered_fours") == 210);
      assert(VAL(line,5) == 14 + i%14);
    }
  }
}

static int bits(unsigned n) {
  int count = 0;
  for (; n; n >>= 1) count += n & 1;
  return count;
}

static void coverage(int i, json_object *game) {
  json_object *w = GET(game,"wheel"), *rows = GET(w,"lines"), *pool = GET(w,"pool");
  int v = i == 1 ? 9 : 10, count = i == 1 ? 32 : 53;
  assert(LEN(rows) == count && LEN(pool) == v);
  for (int p = 0; p < v; ++p) assert(VAL(pool,p) == pools[i][p]);
  assert(INT(w,"cost") == l_games[i]->price*count);
  assert(INT(w,"four_subset_bound") == (i == 1 ? 26 : 50));
  unsigned masks[53] = {0};
  for (int j = 0; j < count; ++j) {
    json_object *row = AT(rows,j);
    assert(LEN(row) == 5);
    for (int k = 0; k < 5; ++k) {
      assert(!k || VAL(row,k) > VAL(row,k-1));
      for (int p = 0; p < v; ++p)
        if (VAL(row,k) == VAL(pool,p)) masks[j] |= 1U << p;
      if (i == 2) assert(VAL(row,k) == VAL(AT(GET(game,"lines"),j),k));
    }
    if (i != 2) assert(masks[j] == wheels[i][j]);
    assert(bits(masks[j]) == 5);
    for (int k = 0; k < j; ++k) assert(masks[j] != masks[k]);
  }
  int checked = 0;
  for (unsigned mask = 0; mask < (1U << v); ++mask) {
    int n = bits(mask);
    if (n != 5 && n != 4) continue;
    bool found = false;
    for (int j = 0; j < count; ++j) found |= bits(mask & masks[j]) >= 4;
    assert(found);
    checked += n == 5;
  }
  assert(checked == (v == 9 ? 126 : 252) && checked == INT(w,"pool_sets"));
  assert(NUM(w,"condition_one_in") == (double)INT(game,"main_sets")/checked);
}

static void sequence(void) {
  /* Every phase of the full joint period, with and without an exact repeat. */
  LLine prev = powerball.example.previous;
  for (int phase = 0; phase < 69*26; ++phase) {
    int start = 20261228 + phase;
    json_object *g = json_object_new_object();
    powerball.describe(g, start, &prev);
    json_object *lines = GET(g,"lines"), *ks = GET(g,"indices");
    assert(LEN(lines) == 10 && LEN(ks) == 10);
    assert(INT(g,"examined") == VAL(ks,9) - start + 1 && INT(g,"examined") <= 69*26);
    for (int j = 0; j < 10; ++j) {
      json_object *row = AT(lines,j);
      int k = VAL(ks,j);
      assert(k >= start && (!j || k > VAL(ks,j-1)));
      const int a[] = {17,29,41,53,61}, b[] = {3,11,7,19,13};
      int sum = 0;
      bool progression = true;
      for (int h = 0; h < 5; ++h) {
        int x = VAL(row,h);
        bool found = false;
        for (int t = 0; t < 5; ++t) found |= x == 1 + (k*a[t]+b[t])%69;
        assert(found && (!h || x > VAL(row,h-1)));
        if (h > 1 && x-VAL(row,h-1) != VAL(row,1)-VAL(row,0)) progression = false;
        sum += x;
      }
      assert(!progression && VAL(row,2) >= 32 && sum >= 120 && sum <= 240);
      assert(VAL(row,5) == 1 + (11*k+5)%26 && VAL(row,5) >= 14);
      for (int h = 0; h < j; ++h) assert(!json_object_equal(row, AT(lines,h)));
    }
    LLine excluded;
    for (int h = 0; h < 5; ++h) excluded.main[h] = VAL(AT(lines,0),h);
    excluded.bonus = VAL(AT(lines,0),5);
    json_object *other = json_object_new_object();
    powerball.describe(other, start, &excluded);
    assert(LEN(GET(other,"lines")) == 10);
    for (int j = 0; j < 9; ++j)
      assert(json_object_equal(AT(lines,j+1), AT(GET(other,"lines"),j)));
    json_object_put(other);
    if (!phase) {
      other = json_object_new_object();
      excluded.bonus = 1;
      powerball.describe(other, start, &excluded);
      assert(json_object_equal(lines, GET(other,"lines")));
      json_object_put(other);
    }
    json_object_put(g);
  }
}

static time_t utc(int year, int month, int day, int hour, int minute) {
  struct tm tm = {.tm_year = year-1900, .tm_mon = month-1, .tm_mday = day,
                  .tm_hour = hour, .tm_min = minute};
  return timegm(&tm);
}

static void calendar(void) {
  const int next[] = {20270101,20261230,20270102};
  for (int i = 0; i < L_GAMES; ++i) {
    const LGame *g = l_games[i];
    time_t midnight = utc(2026,12,g->example.date%100,8,0);
    LSchedule before = l_schedule(g, midnight + 60*g->close - 1);
    assert(!before.closed && before.date == g->example.date);
    assert(before.previous_date == g->example.previous_date);
    assert(l_schedule(g, midnight + 60*g->close).closed);
    assert(l_schedule(g, midnight + 60*g->draw-1).closed);
    LSchedule after = l_schedule(g, midnight + 60*g->draw);
    assert(after.date == next[i] && !after.closed && after.previous_date == before.date);
  }
  const LGame *pb = l_games[1];
  assert(l_schedule(pb, utc(2027,6,8,2,0)).closed);
  assert(l_schedule(pb, utc(2027,6,8,2,59)).date == 20270609);
  assert(l_schedule(pb, utc(2027,3,14,9,59)).minute == 119);
  assert(l_schedule(pb, utc(2027,3,14,10,0)).minute == 180);
  assert(l_schedule(pb, utc(2027,11,7,8,59)).minute == 119);
  assert(l_schedule(pb, utc(2027,11,7,9,0)).minute == 60);
}


static void economics(void) {
  const int totals[] = {290472336,292201338,41416353};
  const int wins[] = {12588912,11750538,1763285};
  const int tier[3][9] = {{1,23,325,7475,20800,478400,436800,3385200,8259888},
                          {1,25,320,8000,20160,504000,416640,3176880,7624512},
                          {1,26,210,5460,8610,223860,114800,559650,850668}};
  const double expected[] = {1.45975752413, .74904974095, .18633051310};
  const int break_even[] = {1138999793,501086413,42934460};
  json_object *r = l_report(L_EXAMPLE_TIME, NULL);
  for (int i = 0; i < L_GAMES; ++i) {
    json_object *g = AT(GET(r,"games"),i), *ev = GET(g,"model");
    assert(INT(g,"outcomes") == totals[i] && INT(g,"winning_outcomes") == wins[i]);
    assert(json_object_array_length(GET(g,"tiers")) == 9);
    for (int j = 0; j < 9; ++j) assert(INT(AT(GET(g,"tiers"),j),"count") == tier[i][j]);
    assert(LEN(GET(g,"non_prize")) == 3);
    int64_t all = wins[i];
    for (int j = 0; j < 3; ++j) {
      int64_t miss = INT(AT(GET(g,"non_prize"),j),"count");
      assert(miss == tier[i][j+6]*(l_games[i]->bonus-1));
      all += miss;
    }
    assert(all == totals[i]);
    picks(i, g);
    coverage(i, g);
    if (i == 0) {
      assert(INT(g,"base_numerator") == 108295340);
      assert(NUM(ev,"multiplier_min") == 2.994 && NUM(ev,"multiplier_max") == 3.018);
      assert(NUM(ev,"lower_min") < NUM(ev,"lower") && NUM(ev,"lower") < NUM(ev,"lower_max"));
      assert(NUM(ev,"no_split_upper") < 5);
    } else if (i == 1) {
      assert(INT(g,"base_numerator") == 93466048 && INT(g,"four_prize_ratio") == 500);
      assert(INT(g,"outcomes")*168 == INT(AT(GET(r,"games"),0),"outcomes")*169);
      assert(!GET(ev,"multiplier") && !GET(ev,"tier_shares"));
    } else {
      assert(7*totals[i] < totals[0] && 7*totals[i] < totals[1]);
      assert(!GET(ev,"lower") && !GET(ev,"multiplier") && INT(ev,"jackpot_only"));
      assert(LEN(GET(ev,"tier_shares")) == 9);
      for (int j = 0; j < 9; ++j) {
        json_object *row = AT(GET(ev,"tier_shares"),j);
        double mean = 3000000.*tier[i][j]/totals[i];
        assert(INT(row,"count") == tier[i][j] && NUM(row,"lambda") == mean);
        assert(fabs(NUM(row,"share") - (1-exp(-mean))/mean) < 1e-12);
      }
    }
    assert(fabs(NUM(ev,"expected_return") - expected[i]) < 1e-10);
    assert(fabs(NUM(ev,"break_even") - break_even[i]) < .5);
    assert(INT(ev,"no_split_break_even") == (int64_t)totals[i]*l_games[i]->price);
    assert(NUM(ev,"net") < 0 && NUM(ev,"share") < 1 && NUM(ev,"sole") < NUM(ev,"share"));
    assert((GET(ev,"cash") == NULL) == (i == 2));
  }
  json_object_put(r);
  r = l_scenario("/api/lottery/model?game=powerball&jackpot=292201338&sales=0");
  assert(r && NUM(r,"share") == 1 && NUM(r,"sole") == 1 && NUM(r,"jackpot_ev") == 1);
  json_object_put(r);
  r = l_scenario("/api/lottery/model?game=powerball&jackpot=0&sales=1");
  assert(r && NUM(r,"share") < 1 && NUM(r,"share") > .99999999 && !NUM(r,"jackpot_ev"));
  json_object_put(r);
  r = l_scenario("/api/lottery/model?game=superlotto-plus&jackpot=0&sales=0");
  assert(r && NUM(r,"net") == -1);
  for (int i = 0; i < 9; ++i) assert(NUM(AT(GET(r,"tier_shares"),i),"share") == 1);
  json_object_put(r);
  assert(!l_scenario("/api/lottery/model?game=powerball&jackpot=1&sales=-1"));
  assert(!l_scenario("/api/lottery/model?game=powerball&jackpot=1&sales=1x"));
  assert(!l_scenario("/api/lottery/model?game=powerball&jackpot=1000000000000&sales=0"));
  assert(!l_scenario("/api/lottery/model?game=other&jackpot=0&sales=1"));
}

static void feed(void) {
  const LGame *g = l_games[1];
  time_t now = utc(2026,12,29,4,0);
  LSchedule when = l_schedule(g, now);
  LDraw snapshot[L_GAMES] = {0};
  snapshot[1] = g->example; /* Previous draw has rolled. Never reuse stale winning numbers. */
  json_object *r = l_report(now, snapshot);
  json_object *pb = AT(GET(r,"games"),1);
  assert(json_object_array_length(GET(pb,"lines")) == 0 && !GET(pb,"model"));
  json_object_put(r);
  json_object *data = json_tokener_parse(
    "{\"DrawGameId\":12,\"NextDraw\":{\"DrawDate\":\"2026-12-30T08:00:00\","
    "\"JackpotAmount\":130000000.0,\"EstimatedCashValue\":58000000.0},"
    "\"MostRecentDraw\":{\"DrawDate\":\"2026-12-28T08:00:00\",\"WinningNumbers\":{"
    "\"0\":{\"Number\":\"32\",\"IsSpecial\":false},\"1\":{\"Number\":\"3\",\"IsSpecial\":false},"
    "\"2\":{\"Number\":\"19\",\"IsSpecial\":false},\"3\":{\"Number\":\"46\",\"IsSpecial\":false},"
    "\"4\":{\"Number\":\"69\",\"IsSpecial\":false},\"5\":{\"Number\":\"26\",\"IsSpecial\":true}}}}");
  assert(!l_parse(g, data, l_schedule(g,L_EXAMPLE_TIME), &snapshot[1]));
  assert(!l_parse(l_games[0], data, when, &snapshot[1]));
  assert(l_parse(g, data, when, &snapshot[1]));
  assert(snapshot[1].previous.main[0] == 3 && snapshot[1].cash == 58000000);
  r = l_report(now, snapshot);
  pb = AT(GET(r,"games"),1);
  assert(json_object_array_length(GET(pb,"lines")) == 10);
  assert(INT(GET(pb,"model"),"jackpot") == 130000000);
  assert(!strcmp(json_object_get_string(GET(pb,"source")), "calottery"));
  json_object_put(r);
  json_object *balls = GET(GET(data,"MostRecentDraw"),"WinningNumbers");
  json_object_object_add(GET(balls,"5"), "Number", json_object_new_string("27"));
  assert(!l_parse(g, data, when, &snapshot[1]));
  json_object_object_add(GET(balls,"5"), "Number", json_object_new_string("3"));
  assert(l_parse(g, data, when, &snapshot[1])); /* mains and bonus are separate pools */
  json_object_object_add(GET(balls,"1"), "Number", json_object_new_string("32"));
  assert(!l_parse(g, data, when, &snapshot[1]));
  json_object_object_del(balls, "4");
  assert(!l_parse(g, data, when, &snapshot[1]));
  json_object_put(data);
}

static void fixed_sets(void) {
  json_object *ref = l_report(L_EXAMPLE_TIME, NULL), *later = l_report(utc(2027,1,20,0,0), NULL);
  for (int i = 0; i < L_GAMES; ++i) {
    json_object *g = AT(GET(later,"games"),i);
    assert(!GET(g,"model") && !GET(g,"previous"));
    if (i == 1) {
      assert(LEN(GET(g,"lines")) == 0 && INT(g,"examined") == 0);
    } else {
      assert(json_object_equal(GET(g,"lines"), GET(AT(GET(ref,"games"),i),"lines")));
    }
  }
  json_object_put(ref);
  json_object_put(later);
}

int main(void) {
  calendar();
  economics();
  sequence();
  feed();
  fixed_sets();
  puts("C17 lottery passed: 73 example lines, 138 wheel rows, 630 pool draws, "
       "1794 Powerball phases, Pacific rollover, all tiers, models and result freshness");
  return 0;
}
