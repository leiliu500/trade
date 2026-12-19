CC ?= cc
CPPFLAGS += -Iinclude -D_POSIX_C_SOURCE=200809L
CFLAGS ?= -O3 -g
CFLAGS += -std=c11 -Wall -Wextra -Wpedantic -Werror
DEPS = libwebsockets json-c libpq libmicrohttpd
SOURCES = src/main.c src/engine.c src/opportunity.c src/state.c src/feed.c src/db.c src/http.c src/persistence.c
.PHONY: all test test-feed test-persistence bench clean sanitize
all: build/cryptod build/opportunity_scan
build:
	mkdir -p build
build/cryptod: $(SOURCES) include/engine.h include/app.h include/opportunity.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $$(pkg-config --cflags $(DEPS)) $(SOURCES) -o $@ $$(pkg-config --libs $(DEPS)) -lm -pthread
build/opportunity_scan: src/opportunity_scan.c src/opportunity.c include/opportunity.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $$(pkg-config --cflags json-c) src/opportunity_scan.c src/opportunity.c -o $@ $$(pkg-config --libs json-c) -lm
build/test_engine: tests/test_engine.c src/engine.c src/opportunity.c include/engine.h include/opportunity.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/test_engine.c src/engine.c src/opportunity.c -o $@ -lm
build/bench_engine: tests/bench_engine.c src/engine.c src/opportunity.c include/engine.h include/opportunity.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/bench_engine.c src/engine.c src/opportunity.c -o $@ -lm
test: build/test_engine
	./build/test_engine
build/test_feed: tests/test_feed.c src/feed.c src/state.c src/engine.c src/opportunity.c include/app.h include/engine.h include/opportunity.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $$(pkg-config --cflags $(DEPS)) tests/test_feed.c src/feed.c src/state.c src/engine.c src/opportunity.c -o $@ $$(pkg-config --libs $(DEPS)) -lm -pthread
test-feed: build/test_feed
	./build/test_feed
build/test_persistence: tests/test_persistence.c src/persistence.c include/app.h include/engine.h include/opportunity.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $$(pkg-config --cflags $(DEPS)) tests/test_persistence.c src/persistence.c -o $@ -pthread
test-persistence: build/test_persistence
	./build/test_persistence
bench: build/bench_engine
	./build/bench_engine
sanitize: | build
	$(CC) $(CPPFLAGS) -std=c11 -g -O1 -Wall -Wextra -fsanitize=address,undefined tests/test_engine.c src/engine.c src/opportunity.c -o build/test_sanitize -lm
	./build/test_sanitize
	$(CC) $(CPPFLAGS) -std=c11 -g -O1 -Wall -Wextra -fsanitize=address,undefined $$(pkg-config --cflags $(DEPS)) tests/test_feed.c src/feed.c src/state.c src/engine.c src/opportunity.c -o build/feed_sanitize $$(pkg-config --libs $(DEPS)) -lm -pthread
	./build/feed_sanitize
	$(CC) $(CPPFLAGS) -std=c11 -g -O1 -Wall -Wextra -fsanitize=address,undefined $$(pkg-config --cflags $(DEPS)) tests/test_persistence.c src/persistence.c -o build/queue_sanitize -pthread
	./build/queue_sanitize
clean:
	rm -rf build
