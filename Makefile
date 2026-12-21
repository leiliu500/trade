CC ?= cc
CPPFLAGS += -Iinclude $(shell pkg-config --cflags libcurl json-c sqlite3 libpq libwebsockets)
CFLAGS ?= -O3 -g
CFLAGS += -std=c17 -Wall -Wextra -Wpedantic -Werror -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE
LDLIBS += $(shell pkg-config --libs libcurl json-c sqlite3 libpq libwebsockets) -lm -lpthread
CORE = src/config.c src/engine.c src/market.c src/ai.c src/memory.c src/postgres.c src/stream.c src/policy.c src/latency.c src/schedule.c src/audit.c

.PHONY: all test sanitize replay bench paper clean
all: build/perp build/schedule-test
build:
	mkdir -p build
build/perp: $(CORE) src/main.c include/perp.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CORE) src/main.c -o $@ $(LDLIBS)
build/schedule-test: $(CORE) src/experiment.c include/perp.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CORE) src/experiment.c -o $@ $(LDLIBS)
build/test: $(CORE) tests/test.c include/perp.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CORE) tests/test.c -o $@ $(LDLIBS)
test: build/test build/perp
	./build/test
	./tests/cli.sh
sanitize: | build
	$(CC) $(CPPFLAGS) $(filter-out -O3,$(CFLAGS)) -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(CORE) tests/test.c -o build/test-san $(LDLIBS)
	ASAN_OPTIONS=detect_leaks=1 ./build/test-san
replay: build/perp
	./build/perp replay --db :memory:
bench: build/perp
	./build/perp bench
paper: build/perp
	./build/perp paper
clean:
	rm -rf build
