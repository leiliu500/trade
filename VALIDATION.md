# Validation record

Checked December 19, 2026 in the supplied Linux x86-64 workspace. These checks establish implementation behavior, **not strategy profitability**.

| Check | Result |
|---|---|
| C11 build with `-Wall -Wextra -Wpedantic -Werror` | Passed in Debian Docker build environment |
| Core accounting/risk tests | Passed: delayed fills, fees, partial exits, stale feeds, drawdown halt, elapsed-time warmup, bounded rings, invalid inputs |
| Kraken parser tests | Passed: live timestamp schema, quote validation, duplicate trade IDs, malformed messages, exchange state and subscription failures |
| Concurrent persistence queue | Passed: bounded capacity, FIFO ordering, immutable snapshots, draining, and failure flag |
| AddressSanitizer + UndefinedBehaviorSanitizer | Core, parser, and concurrent queue suites passed in Docker |
| CSV replay | Passed: fills and fees, accounting identity, prefix causality, no forced entries on flat data, invalid input rejection |
| Actual PostgreSQL integration | Passed: complete fill/event sequence, clean stop, database-loss stop, recovery marking interrupted sessions, retained earlier history |
| Live Kraken smoke test | BTC/USD and ETH/USD quotes received through public WebSocket v2; exchange reported online |
| Running Compose stack | PostgreSQL and C service healthy; observed database snapshot queue depth zero |
| Browser | Desktop/mobile layout, chart window, tabs, event filter, CSV download, session switching; no JavaScript/CSP errors |

Representative optimized core benchmark: 200,000 iterations, two assets, 14 synthetic fills, 50,544 bytes of engine state. The Docker build run measured **0.275 µs mean, 0.239 µs p50, 0.403 µs p95, 0.461 µs p99, 48.878 µs maximum**. Values vary across runs and host load. The workload includes a small number of fill branches, so percentiles mostly describe ordinary decisions rather than order-execution branches.

During a live feed check, mean decision computation was approximately **5–6 µs**, with a 100 ms requested decision cadence. Live and tight-loop benchmark timings differ because cache residency, scheduling, and runtime load differ. Neither measurement includes network latency, TLS/JSON parsing, snapshot copies, persistence, or an actual exchange order. This implementation sends no exchange orders.

The synthetic replay completed 10 round trips and charged $161.76 in simulated fees under default configuration. Those intentionally exaggerated price paths are a correctness fixture, not a performance sample. No representative historical/out-of-sample profitability claim has been tested. Live observations showed the cost filter rejecting insufficient signals, as intended.

Browser screenshots are generated locally under the ignored `test-results/` directory. See `README.md` for reproducible commands and known execution-model limitations.
