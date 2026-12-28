#include "lottery.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Standalone validation and reproduction without a trading process. */
int main(int argc, char **argv) {
  time_t now = L_EXAMPLE_TIME;
  LDraw draws[L_GAMES] = {0};
  json_object *report = NULL;
  if (argc == 2 && !strcmp(argv[1], "--live")) {
    now = time(NULL);
    if (curl_global_init(CURL_GLOBAL_DEFAULT)) return 1;
    for (int i = 0; i < L_GAMES; ++i)
      if (!l_fetch(l_games[i], now, &draws[i]))
        fprintf(stderr, "%s current result unavailable\n", l_games[i]->name);
    curl_global_cleanup();
  } else if (argc == 3 && !strcmp(argv[1], "--at")) {
    char *end;
    now = (time_t)strtoll(argv[2], &end, 10);
    if (*end || now < 1167609600 || now >= 4102444800) return 2;
  } else if (argc == 5 && !strcmp(argv[1], "--model")) {
    char path[160];
    int n = snprintf(path, sizeof(path), "/api/lottery/model?game=%s&jackpot=%s&sales=%s",
                     argv[2], argv[3], argv[4]);
    if (n < 0 || (size_t)n >= sizeof(path) || !(report = l_scenario(path))) return 2;
  } else if (argc != 1 && !(argc == 2 && !strcmp(argv[1], "--example"))) {
    fputs("Usage: nova-lottery [--example | --live | --at UNIX_SECONDS | --model GAME JACKPOT SALES]\n", stderr);
    return 2;
  }
  if (!report) report = l_report(now, draws);
  puts(json_object_to_json_string_ext(report, JSON_C_TO_STRING_PRETTY));
  json_object_put(report);
  return 0;
}
