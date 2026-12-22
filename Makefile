CC ?= cc
CPPFLAGS += -Iinclude $(shell pkg-config --cflags json-c libpq libcurl)
CFLAGS ?= -O3 -g
CFLAGS += -std=c17 -Wall -Wextra -Wpedantic -Werror -D_DEFAULT_SOURCE -D_XOPEN_SOURCE=700
LDLIBS += $(shell pkg-config --libs json-c libpq libcurl) -lm -lpthread
CORE = src/engine.c src/state.c src/feed.c src/ai.c src/record.c src/research.c src/checkpoint.c src/policy.c src/budget.c
.PHONY: all test sanitize bench clean
all: build/flux build/test-pg
build:
	mkdir -p build
build/flux: $(CORE) src/storage.c src/http.c src/stream.c src/main.c include/flux.h Makefile | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CORE) src/storage.c src/http.c src/stream.c src/main.c -o $@ $(LDLIBS) $(shell pkg-config --libs libwebsockets)
build/test-flux: $(CORE) tests/test.c include/flux.h Makefile | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CORE) tests/test.c -o $@ $(LDLIBS)
build/test-pg: $(CORE) tests/test_pg.c include/flux.h Makefile | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CORE) tests/test_pg.c -o $@ $(LDLIBS)
test: build/test-flux
	./build/test-flux
sanitize: | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(CORE) tests/test.c -o build/test-flux-san $(LDLIBS)
	ASAN_OPTIONS=detect_leaks=1 ./build/test-flux-san
bench: build/flux
	./build/flux bench
clean:
	rm -f build/flux build/test-flux build/test-flux-san

.PHONY: nova nova-test nova-bench
nova:
	$(MAKE) -f nova/Makefile
nova-test:
	$(MAKE) -f nova/Makefile test
nova-bench:
	$(MAKE) -f nova/Makefile bench
