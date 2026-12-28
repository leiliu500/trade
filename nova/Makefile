CC ?= cc
NFLAGS = -Inova/include $(shell pkg-config --cflags json-c libpq libcurl) -std=c17 -D_DEFAULT_SOURCE -D_XOPEN_SOURCE=700 -Wall -Wextra -Wpedantic -Werror
NLIBS = $(shell pkg-config --libs json-c libpq libcurl) -lm -lpthread
NCORE = nova/src/engine.c nova/src/crypto.c nova/src/qqq.c nova/src/strategy.c nova/src/state.c nova/src/feed.c nova/src/cohorts.c nova/src/selection.c
LOTTERY = nova/lottery/game.c nova/lottery/report.c nova/lottery/results.c \
          nova/lottery/mega_millions.c nova/lottery/powerball.c nova/lottery/superlotto_plus.c
NSRC = $(NCORE) $(LOTTERY) nova/src/codec.c nova/src/api.c nova/src/catalog.c nova/src/stream.c nova/src/ai.c nova/src/storage.c nova/src/http.c nova/src/main.c
.PHONY: all test sanitize bench
all: build/nova build/test-nova-pg build/nova-research build/nova-lottery
build:
	mkdir -p build
build/nova: $(NSRC) nova/include/nova.h nova/lottery/lottery.h nova/lottery/report.h nova/Makefile | build
	$(CC) $(NFLAGS) -O3 -g $(NSRC) -o $@ $(NLIBS) -lwebsockets -lmsgpackc
build/test-nova: $(NCORE) nova/tests/core.c nova/include/nova.h nova/Makefile | build
	$(CC) $(NFLAGS) -O2 -g $(NCORE) nova/tests/core.c -o $@ $(NLIBS)
test: build/test-nova lottery-test
	./build/test-nova
build/audit-nova-spy: $(NCORE) nova/tools/audit_spy.c nova/include/nova.h nova/Makefile | build
	$(CC) $(NFLAGS) -O2 -g $(NCORE) nova/tools/audit_spy.c -o $@ $(NLIBS) -Wl,--wrap=n_features
build/audit-nova-qqq-options: $(NCORE) nova/tools/audit_spy.c nova/include/nova.h nova/Makefile | build
	$(CC) $(NFLAGS) -DAUDIT_QQQ -O2 -g $(NCORE) nova/tools/audit_spy.c -o $@ $(NLIBS) -Wl,--wrap=n_features
build/audit-nova-qqq: $(NCORE) nova/tools/audit_qqq_entries.c nova/include/nova.h nova/Makefile | build
	$(CC) $(NFLAGS) -O2 -g $(NCORE) nova/tools/audit_qqq_entries.c -o $@ $(NLIBS)
build/audit-nova-crypto: $(NCORE) nova/tools/audit_crypto.c nova/include/nova.h nova/Makefile | build
	$(CC) $(NFLAGS) -DNOVA_CRYPTO_AUDIT -O2 -g $(NCORE) nova/tools/audit_crypto.c -o $@ $(NLIBS)
build/test-nova-codec: $(NCORE) nova/src/codec.c nova/tests/codec.c nova/include/nova.h nova/Makefile | build
	$(CC) $(NFLAGS) -O2 -g $(NCORE) nova/src/codec.c nova/tests/codec.c -o $@ $(NLIBS) -lmsgpackc
codec-test: build/test-nova-codec
	./build/test-nova-codec
build/test-nova-pg: $(NCORE) nova/src/storage.c nova/tests/storage.c nova/include/nova.h nova/Makefile | build
	$(CC) $(NFLAGS) -O2 -g $(NCORE) nova/src/storage.c nova/tests/storage.c -o $@ $(NLIBS)
sanitize: | build
	$(CC) $(NFLAGS) -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer $(NCORE) nova/tests/core.c -o build/test-nova-san $(NLIBS)
	ASAN_OPTIONS=detect_leaks=1 ./build/test-nova-san
	$(CC) $(NFLAGS) -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer $(NCORE) nova/src/codec.c nova/tests/codec.c -o build/test-nova-codec-san $(NLIBS) -lmsgpackc
	ASAN_OPTIONS=detect_leaks=1 ./build/test-nova-codec-san
bench: build/nova
	./build/nova bench

STREAM_MOCKS = n_mono n_wall lws_create_context lws_client_connect_via_info lws_get_opaque_user_data \
  lws_service lws_set_timeout lws_callback_on_writable lws_is_final_fragment lws_remaining_packet_payload
build/test-nova-stream: $(NCORE) nova/src/codec.c nova/src/stream.c nova/tests/stream.c nova/include/nova.h nova/Makefile | build
	$(CC) $(NFLAGS) -O2 -g $(filter %.c,$^) -o $@ $(NLIBS) -lmsgpackc -lwebsockets $(foreach fn,$(STREAM_MOCKS),-Wl,--wrap=$(fn))
.PHONY: stream-test
stream-test: build/test-nova-stream
	./build/test-nova-stream

build/test-nova-ai: $(NCORE) nova/src/ai.c nova/tests/ai.c nova/include/nova.h nova/Makefile | build
	$(CC) $(NFLAGS) -O2 -g $(filter %.c,$^) -o $@ $(NLIBS) -Wl,--wrap=n_wall -Wl,--wrap=usleep
.PHONY: ai-test
ai-test: build/test-nova-ai
	./build/test-nova-ai

RESEARCH = $(NCORE) nova/src/api.c nova/research/book.c nova/research/options.c nova/research/perps.c nova/research/feeds.c nova/research/ledger.c
RFLAGS = $(NFLAGS) -Inova/research -ffunction-sections -fdata-sections
RLIBS = $(NLIBS) -Wl,--gc-sections -lsqlite3
build/nova-research: $(RESEARCH) nova/research/main.c nova/research/research.h nova/include/nova.h nova/Makefile | build
	$(CC) $(RFLAGS) -O2 -g $(filter %.c,$^) -o $@ $(RLIBS)
build/test-nova-research: $(RESEARCH) nova/tests/native_research.c nova/research/research.h nova/include/nova.h nova/Makefile | build
	$(CC) $(RFLAGS) -O2 -g $(filter %.c,$^) -o $@ $(RLIBS)
.PHONY: research-test research-proof research-sanitize
research-test: build/test-nova-research
	./build/test-nova-research
research-sanitize: | build
	$(CC) $(RFLAGS) -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer $(RESEARCH) nova/tests/native_research.c -o build/test-research-san $(RLIBS)
	ASAN_OPTIONS=detect_leaks=1 ./build/test-research-san
LEAN ?= lean
research-proof:
	$(LEAN) nova/research/Rules.lean

LFLAGS = -Inova/lottery $(shell pkg-config --cflags json-c libcurl) -std=c17 -D_DEFAULT_SOURCE -Wall -Wextra -Wpedantic -Werror
LLIBS = $(shell pkg-config --libs json-c libcurl) -lm -lpthread
build/nova-lottery: $(LOTTERY) nova/lottery/main.c nova/lottery/lottery.h nova/lottery/report.h nova/Makefile | build
	$(CC) $(LFLAGS) -O2 -g $(filter %.c,$^) -o $@ $(LLIBS)
build/test-nova-lottery: $(LOTTERY) nova/tests/lottery.c nova/lottery/lottery.h nova/lottery/report.h nova/Makefile | build
	$(CC) $(LFLAGS) -O2 -g $(filter %.c,$^) -o $@ $(LLIBS)
.PHONY: lottery-test lottery-sanitize lottery-proof
lottery-test: build/test-nova-lottery build/nova-lottery
	./build/test-nova-lottery
lottery-sanitize: | build
	$(CC) $(LFLAGS) -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer $(LOTTERY) nova/tests/lottery.c -o build/test-lottery-san $(LLIBS)
	ASAN_OPTIONS=detect_leaks=1 ./build/test-lottery-san
lottery-proof:
	$(LEAN) nova/lottery/MegaMillions.lean
	$(LEAN) nova/lottery/Powerball.lean
	$(LEAN) nova/lottery/SuperLottoPlus.lean
