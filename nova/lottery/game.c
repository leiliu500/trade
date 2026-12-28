#include "lottery.h"

const LGame *const l_games[L_GAMES] = {&mega_millions, &powerball, &superlotto_plus};

/* US Pacific rules since 2007. Never change the trading process's TZ.
   DST starts on the second Sunday of March at 10 UTC and ends on the
   first Sunday of November at 09 UTC. */
static time_t sunday(int year, int month, int first, int hour) {
  struct tm tm = {.tm_year = year, .tm_mon = month, .tm_mday = first, .tm_hour = hour};
  time_t t = timegm(&tm);
  return t + ((7 - tm.tm_wday) % 7) * 86400;
}

static int date_key(time_t day) {
  struct tm tm;
  gmtime_r(&day, &tm);
  return (1900 + tm.tm_year) * 10000 + (1 + tm.tm_mon) * 100 + tm.tm_mday;
}

LSchedule l_schedule(const LGame *g, time_t now) {
  struct tm tm;
  gmtime_r(&now, &tm);
  bool summer = now >= sunday(tm.tm_year, 2, 8, 10) && now < sunday(tm.tm_year, 10, 1, 9);
  time_t local = now - (summer ? 7 : 8) * 3600;
  gmtime_r(&local, &tm);
  int minute = tm.tm_hour * 60 + tm.tm_min;
  int next = minute >= g->draw;
  while (!(g->days & (1 << ((tm.tm_wday + next) % 7)))) ++next;
  int prev = next - 1;
  while (!(g->days & (1 << ((tm.tm_wday + prev + 7) % 7)))) --prev;
  return (LSchedule){date_key(local + next * 86400), date_key(local + prev * 86400),
                     minute, next == 0 && minute >= g->close};
}

bool l_valid(const LGame *g, const LLine *line) {
  for (int j = 0; j < 5; ++j)
    if (line->main[j] < 1 || line->main[j] > g->main ||
        (j && line->main[j] <= line->main[j-1])) return false;
  return line->bonus >= 1 && line->bonus <= g->bonus;
}
