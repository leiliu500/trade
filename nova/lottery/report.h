#ifndef NOVA_LOTTERY_REPORT_H
#define NOVA_LOTTERY_REPORT_H

#include "lottery.h"

/* Transport only. Each game supplies its own counts, rows and valuation. */
#define ADD(o,k,v) json_object_object_add((o),(k),(v))
#define INT(o,k,v) ADD(o,k,json_object_new_int64(v))
#define NUM(o,k,v) ADD(o,k,json_object_new_double(v))
#define STR(o,k,v) ADD(o,k,json_object_new_string(v))
#define BOOL(o,k,v) ADD(o,k,json_object_new_boolean(v))

json_object *l_numbers(const int *numbers, int count);
void l_ticket(json_object *lines, const int main[5], int bonus);
void l_tier(json_object *rows, int matches, bool bonus, int64_t count, double odds, int base);
void l_design(json_object *game, const int *pool, int size, json_object *rows,
              int cost, int bound, int sets, double condition);

#endif
