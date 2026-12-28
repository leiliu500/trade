#ifndef NOVA_LOTTERY_H
#define NOVA_LOTTERY_H

#include <json-c/json.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

enum { L_GAMES = 3 };
#define L_EXAMPLE_TIME 1798488000 /* Dec 28, 2026, noon Pacific */

typedef struct {
  int main[5], bonus;
} LLine;

typedef struct {
  int date, previous_date; /* YYYYMMDD, Pacific civil dates */
  LLine previous;
  int64_t jackpot, cash;
} LDraw;

typedef struct {
  const char *id, *name, *label;
  int feed_id, main, bonus, price;
  int days, close, draw; /* weekday mask (Sunday = bit 0), minutes since midnight */
  int sales;
  LDraw example;
  void (*describe)(json_object *game, int date, const LLine *previous);
  json_object *(*model)(int64_t jackpot, int64_t cash, int64_t sales);
} LGame;

extern const LGame mega_millions, powerball, superlotto_plus;
extern const LGame *const l_games[L_GAMES];

typedef struct {
  int date, previous_date, minute;
  bool closed;
} LSchedule;

LSchedule l_schedule(const LGame *game, time_t now);
bool l_valid(const LGame *game, const LLine *line);

json_object *l_report(time_t now, const LDraw draws[L_GAMES]);
json_object *l_scenario(const char *path);
bool l_parse(const LGame *game, json_object *data, LSchedule schedule, LDraw *draw);
bool l_fetch(const LGame *game, time_t now, LDraw *draw);
json_object *l_dashboard(void);
void l_shutdown(void);

#endif
