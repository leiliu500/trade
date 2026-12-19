# Validation record

Checked December 19, 2026 in the supplied Linux x86-64 workspace. These checks establish implementation behavior, **not strategy profitability**. The original implementation results below are retained; see the v2 update at the end for the current indicator suite.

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

## Multi-window v2 update

The two-minute [market-timescale study](reports/market-timescales.md) and its JSON summary record 1,378 BTC quote updates and 2,031 ETH quote updates. It supports keeping a 100 ms decision timer for this prototype and does not establish a profitable holding period.

Added tests verify flow consistency at matching observation times for 10 ms versus 100 ms decisions, opposing fast/slow flow, out-of-order flow timestamps, quote-response sign and decay, quote freshness, and rejection of entry signals without a sufficiently recent trade. Core/feed/queue sanitizer suites, replay prefix causality, and isolated PostgreSQL fill persistence and failure recovery passed with the new indicators. The default synthetic replay still completed 10 round trips and charged $161.35 in simulated fees; this remains a correctness test only.

The expanded local benchmark measured **0.390 µs mean / 0.619 µs p99** for the decision step and **0.524 µs mean / 0.837 µs p99** for both assets' quote/trade ingestion plus the decision. Observed maxima were approximately 122.5 µs, illustrating scheduling/outlier effects. Engine state is now **50,864 bytes**. Both timings exclude networking, JSON/TLS parsing, snapshot copies and persistence. Live dashboard timing covers only the decision step; event-ingestion indicator work is excluded.

The v2 service was deployed to the paper dashboard on port 3001. Its public API reported both live feeds connected, PostgreSQL available, and queue depth zero; an initial live decision timing sample averaged approximately **6.98 µs**. Browser checks passed for all 12 indicator cells, finite API indicator values, desktop/mobile layout, read-only endpoints, session history, chart controls, filtering, and CSV export. Deployment starts a fresh paper session and retains preceding sessions.

## Database opportunity investigation

The frozen database audit covers **12,522 samples per asset**, from 02:40:56.958 through 06:09:59.644 UTC. It found 36 BTC and 55 ETH research candidates with volatility-adjusted thresholds. Of 86 measurable 120-second quote outcomes, 38 captured positive raw price movement and **zero were positive after the selected basic-tier fees and modeled slippage**. These are retrospective, potentially overlapping quote studies, not actual trades. See [the investigation](reports/database-findings-2026-12-19.md) and its JSON report for censoring rules, timing bounds, assumptions, and reproducible commands.

The extension is explicitly research-only; production order policy remains `pulse-multiwindow-v2`. Unit tests cover candidate warmup, cooldown, breakout/recovery detection, separate volatility thresholds, gap reset and cost diagnostics. C scanner prefix-causality tests and database-audit tests passed; the latter compare the sliding hindsight-bound algorithm against a brute-force reference and verify fee arithmetic and chronological split purging. Existing core/feed/queue AddressSanitizer and UndefinedBehaviorSanitizer suites and execution replay tests passed.

The full in-memory quote/trade-plus-decision benchmark measured **0.505 µs mean / 0.693 µs p99** on a representative Docker run; the observed maximum was 136.789 µs. State is **55,248 bytes**, with 128 preallocated research midpoint records per asset. Timing excludes network, parsing, scheduling, serialization and persistence.

The research extension was deployed and the public API verified with live Kraken data, a healthy database, and zero persistence backlog. Browser checks passed for the research cards and existing desktop/mobile functions. PostgreSQL verification confirmed the separate adaptive thresholds were saved for BTC and ETH. Production entry policy and basic-tier fee assumptions remain unchanged.
