CC ?= cc
PKGS := json-c zlib libcurl libpq libmicrohttpd libwebsockets
FLAGS := -D_GNU_SOURCE -std=c11 -pedantic -Wall -Wextra -Werror -Icore $(shell pkg-config --cflags $(PKGS))
LIBS := $(shell pkg-config --libs $(PKGS)) -lm -pthread
CFLAGS ?= -O3 -g
MODEL := core/market.c core/portfolio.c core/signal.c core/micro.c core/research.c core/coordinator.c core/diagnostics.c core/render.c
SERVICE := core/main.c core/socket.c core/service.c

.PHONY: all check sanitize
all: meridian
meridian: $(MODEL) $(SERVICE) core/desk.h core/control.inc core/agents.inc core/renewal.inc core/manual.inc
	$(CC) $(FLAGS) $(CFLAGS) $(MODEL) $(SERVICE) -o $@ $(LIBS)
offline: $(MODEL) core/main.c core/desk.h
	$(CC) $(FLAGS) $(CFLAGS) -DOFFLINE $(MODEL) core/main.c -o $@ $(LIBS)
verify: $(MODEL) checks/model.c core/desk.h
	$(CC) $(FLAGS) $(CFLAGS) $(MODEL) checks/model.c -o $@ $(LIBS)
verify-db: $(MODEL) core/service.c core/control.inc core/agents.inc core/renewal.inc core/manual.inc checks/model.c checks/research-db.c core/desk.h
	$(CC) $(FLAGS) $(CFLAGS) $(MODEL) checks/research-db.c -o $@ $(LIBS)
check: verify
	./verify
sanitize:
	$(CC) $(FLAGS) -g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined -no-pie $(MODEL) checks/model.c -o verify-san $(LIBS)
	./verify-san
