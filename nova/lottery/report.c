#include "report.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

json_object *l_numbers(const int *values, int count) {
  json_object *a = json_object_new_array();
  for (int i = 0; i < count; ++i) json_object_array_add(a, json_object_new_int(values[i]));
  return a;
}

void l_ticket(json_object *lines, const int main[5], int bonus) {
  json_object *a = l_numbers(main, 5);
  json_object_array_add(a, json_object_new_int(bonus));
  json_object_array_add(lines, a);
}

void l_tier(json_object *rows, int matches, bool bonus, int64_t count, double odds, int base) {
  json_object *row = json_object_new_object();
  INT(row, "matches", matches);
  BOOL(row, "bonus", bonus);
  INT(row, "count", count);
  NUM(row, "one_in", odds);
  if (base) INT(row, "base", base);
  json_object_array_add(rows, row);
}

void l_design(json_object *game, const int *pool, int size, json_object *rows,
              int cost, int bound, int sets, double condition) {
  json_object *w = json_object_new_object();
  ADD(w, "pool", l_numbers(pool, size));
  ADD(w, "lines", rows);
  INT(w, "cost", cost);
  INT(w, "four_subset_bound", bound);
  INT(w, "pool_sets", sets);
  NUM(w, "condition_one_in", condition);
  ADD(game, "wheel", w);
}

/* A scenario has no cash estimate. Only the three game names and bounded
   whole-dollar/whole-ticket inputs are accepted. No account state is read. */
json_object *l_scenario(const char *path) {
  char id[24], j[13], s[13], extra;
  if (sscanf(path, "/api/lottery/model?game=%23[a-z-]&jackpot=%12[0-9]&sales=%12[0-9]%c",
             id, j, s, &extra) != 3) return NULL;
  for (int i = 0; i < L_GAMES; ++i) {
    const LGame *g = l_games[i];
    if (!strcmp(id, g->id))
      return g->model(strtoll(j, NULL, 10), 0, strtoll(s, NULL, 10));
  }
  return NULL;
}

static json_object *game_json(const LGame *g, LSchedule when, const LDraw *live) {
  json_object *o = json_object_new_object();
  STR(o, "id", g->id);
  STR(o, "name", g->name);
  STR(o, "label", g->label);
  INT(o, "main", g->main);
  INT(o, "bonus", g->bonus);
  INT(o, "price", g->price);
  INT(o, "date", when.date);
  INT(o, "previous_date", when.previous_date);
  INT(o, "draw", g->draw);
  INT(o, "close", g->close);
  BOOL(o, "closed", when.closed);
  json_object *days = json_object_new_array();
  for (int i = 0; i < 7; ++i)
    if (g->days & (1<<i)) json_object_array_add(days, json_object_new_int(i));
  ADD(o, "days", days);
  const LDraw *draw = NULL;
  if (live && live->date == when.date && live->previous_date == when.previous_date &&
      l_valid(g, &live->previous))
    draw = live;
  else if (g->example.date == when.date && g->example.previous_date == when.previous_date)
    draw = &g->example;

  STR(o, "source", !draw ? "pending" : draw == live ? "calottery" : "document");
  if (draw) {
    json_object *prev = l_numbers(draw->previous.main, 5);
    json_object_array_add(prev, json_object_new_int(draw->previous.bonus));
    ADD(o, "previous", prev);
    if (draw->jackpot > 0)
      ADD(o, "model", g->model(draw->jackpot, draw->cash, g->sales));
  }
  INT(o, "sales", g->sales);
  g->describe(o, when.date, draw ? &draw->previous : NULL);
  return o;
}

json_object *l_report(time_t now, const LDraw draws[L_GAMES]) {
  json_object *o = json_object_new_object(), *games = json_object_new_array();
  STR(o, "revision", "per-game-v2");
  INT(o, "at", now);
  for (int i = 0; i < L_GAMES; ++i) {
    LSchedule when = l_schedule(l_games[i], now);
    if (!i) INT(o, "minute", when.minute);
    json_object_array_add(games, game_json(l_games[i], when, draws ? &draws[i] : NULL));
  }
  ADD(o, "games", games);
  return o;
}
