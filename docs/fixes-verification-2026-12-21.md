# FLUX fixes and deployment verification — 2026-12-21

The corrected C engine is deployed at http://18.145.50.118:3001/ with live Kraken data and simulated execution. PostgreSQL history and the original account are retained. No real exchange orders are enabled. Profitability remains unproven.

## Corrected failures

- **AI execution memory:** JSONB numeric matching accepts both historical `lane: 0.0` and new integer `lane: 0`. Recent trades, reviews and asset aggregates load in one consistent read-only transaction. Any failed query prevents a model request; memory failures and freshness are visible through the API/dashboard and health endpoint.
- **Malformed market packets:** null, incorrectly typed, impossible and malformed timestamps are rejected without dereferencing null. Packet length, array item types and trailing garbage are checked.
- **Portfolio allocation:** one champion owner per asset for new allocations. Existing legacy positions retain their exit rules and settle before another allocation in that asset. Shadows remain independent of champion capital.
- **Cost-aware evidence and exploration:** causal bid/ask horizon markouts subtract fees, slippage and estimated funding. Each asset/agent/side/strength bucket retains 64 samples separated by at least one holding horizon. Larger size requires at least 30 samples and a positive mean minus one standard error. Otherwise eligible signals can trade up to $50 at default capital, with five-minute post-exit pacing and a separate $25 cumulative exploration-loss budget. Passive observations and shadow trading continue if that budget is exhausted. These estimates are not actual stop/target strategy returns or a profitability guarantee.
- **Per-asset evaluation:** independent BTC/ETH/SOL thresholds, evaluation windows, window drawdown, policy versions and trial IDs. Lifetime loss history no longer contaminates freshly reset evaluation drawdown. Comparisons use bps returns to account for differing trade sizes. Completed cohorts pause entries while positions settle.
- **AI proposal validation:** bounded weights first enter a frozen candidate/control shadow trial. They cannot change active paper weights merely by passing JSON validation. Proposals expire if unstaged for 20 minutes; trials and approved weights have separate 24-hour deadlines. Promotion requires at least one hour, 30 candidate exits, positive net results and an approximate two-standard-error comparison above the control mean. Active trials cannot be overwritten by another review.
- **Latency reporting:** dashboard separates parser/decision processing, connected quote cadence and simulated intent-to-fill delay. Offline/restart gaps do not masquerade as connected quote cadence. Existing top-of-book feed cadence is unchanged.
- **Recovery and replay:** explicit v7-to-v8 checkpoint migration preserves account history, open positions and risk state. V8 persists research epochs, budgets and trials. Replay initializes research time from the first captured packet rather than wall time.

## Verification

- 470 C regression checks pass, covering parsing, accounting, risk, allocation, calibration, AI trials, migration, replay time and health.
- Docker build passes AddressSanitizer and UndefinedBehaviorSanitizer with leak detection.
- PostgreSQL integration tests pass in isolated `flux_test`: old/new numeric lane handling, shadow exclusion, complete memory, failed-query behavior, recovery and actual restored checkpoint migration.
- Isolated live preview restores the historical paper account and produces new exploratory trades under the shared allocation rules.
- Deployed dashboard passes Playwright desktop and 390-pixel mobile checks: no JavaScript errors or horizontal overflow.
- Production migration preserves original `started_ms=1797835713139` and cumulative trade counters. A subsequent v8 restart preserves research start time, trial IDs, staged AI candidate and exploration-loss accounting.
- Live AI memory reports 24 completed-trade rows, 12 agent/asset aggregates and zero memory errors. The first new model response stages a shadow candidate without incrementing active policy revisions. After restart the engine resumes that trial without requesting a replacement candidate.
- Final observed service state: engine and PostgreSQL healthy, all three markets fresh, no audit/capture drops in the restarted process. Two historical BTC champion positions were still settling; the new allocator had added no competing BTC position.

## Recorded-session replay

The final build replayed 29,025 captured packets / 14,314 quote events from the available session, using the same parsing, signals, sizing and accounting. All 39 champion entries closed, including final sample-boundary closure. Net P&L was **-$1.98**, fees **$1.93**, maximum marked drawdown **$2.05**, and average simulated fill delay **1,001 ms**. AI was disabled in replay because historical model responses are not reconstructed. No policy promotion qualified. This is a short functional replay, not held-out validation or proof that the strategy is profitable. It is not directly comparable to historical production P&L with different sizing and AI activity.

Full replay state: [fixes-replay-2026-12-21.json](fixes-replay-2026-12-21.json).

## Remaining limits

- Positive trading expectancy has not been demonstrated. Forward performance after all costs, including AI and hosting, is still required.
- Kraken ingestion uses ticker/trade channels, not a full L2 book. Microsecond local computation does not imply microsecond or nanosecond exchange execution. Observed simulated fills remain around one second with this feed.
- There is no private order adapter, live account reconciliation, liquidation model or venue-native protection. The `live` command remains rejected.
- Checkpoints remain native same-ABI structures with explicit supported-version migration. Raw market captures need an operational retention policy; they are not automatically pruned.
- Statistical screening uses approximate standard errors, not formal proof; regime changes, correlated signals and repeated selection remain limitations.

## Recovery materials

Pre-change source and database backups are under `archives/pre-fixes-20261221/`; `deployment.dump` is the later pre-deployment database backup. Original restart archives and old historical Docker volumes remain intact. The temporary preview container was removed; the isolated test database remains available for regression checks.
