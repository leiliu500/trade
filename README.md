# Pulse — BTC/ETH paper trading in C

A running paper-trading research system using Kraken's free public WebSocket v2 feed. The C service handles BTC/USD and ETH/USD, computes custom indicators in memory, simulates delayed executions, stores its ledger in PostgreSQL, and serves a live dashboard. **No real orders are submitted. Profitability has not been established.**

## Run

```sh
cp .env.example .env
docker compose up -d --build
```

Open **http://localhost:3001**, or **http://18.145.50.118:3001** on this EC2 deployment. On installations with standalone Compose, use `docker-compose` instead of `docker compose`.

```sh
docker compose logs -f trader
docker compose down                 # preserves the database volume
```

The dashboard binds to all host interfaces on port 3001 for EC2 access. The EC2 security group must allow inbound TCP 3001 from your browser's public IP. Set `DASHBOARD_BIND=127.0.0.1` in `.env` for local-only access. PostgreSQL has no published host port, and the application runs as a non-root user with a read-only container filesystem. If changing the supplied local database password, use a URL-safe value in `.env`; changing it after PostgreSQL initializes also requires updating the database role password.

Live data is the default. To exercise the dashboard without the exchange:

```sh
FEED_MODE=demo docker compose up -d --force-recreate trader
# Restore live public data:
FEED_MODE=kraken docker compose up -d --force-recreate trader
```

Demo prices are deliberately exaggerated synthetic trends and reversals. Demo profits are not evidence of market profitability. Every process start creates a **new paper session and starting balance**; previous sessions remain selectable in the dashboard. Open paper positions are preserved in the old session's final snapshot, not rolled into the new account. Automatic trader restart is disabled to avoid silently resetting a risk halt.

## Memory and latency

The latency-sensitive strategy has one owner thread and fixed-size state. `engine_step()` does not issue heap-allocation calls, SQL, network requests, or blocking locks.

| Component | Implementation |
|---|---|
| Quotes, indicators, portfolio | Two fixed market structs; approximately 54 KiB total engine state including opportunity windows |
| Recent fills / events | Two 128-entry circular buffers |
| Equity chart history | 300 entries, sampled at approximately 1 Hz |
| PostgreSQL handoff | 64 preallocated engine snapshots; approximately 3.37 MiB, touched before feed startup |
| Queue synchronization | C11 single-producer/single-consumer acquire/release atomics; no producer wait |
| Dashboard publication | In-memory copy with `pthread_mutex_trylock`; a busy reader cannot block the trading thread |
| WebSocket assembly | Fixed 256 KiB receive buffer; oversized messages disconnect |
| Persistence | Separate writer thread; atomic sample/fill/event/latest transaction approximately once per second |

`DECISION_MS` sets the strategy schedule from **1 to 1,000 ms**, default **100 ms**. It is independent of per-decision compute latency. EWMA coefficients and return rates use elapsed time, so a faster schedule does not turn a 30-second warmup into 30 milliseconds. Kraken messages are consumed as they arrive. All positions, cash, filters, and risk decisions stay in memory.

Run `make bench` to measure the two-asset computation path on your own hardware. The benchmark reports mean, p50, p95, p99, and maximum over 200,000 iterations including synthetic entries and exits, separately for the decision step and for both assets' quote/trade ingestion plus the decision. Live telemetry reports observed mean and maximum `engine_step()` duration; indicator updates in quote/trade ingestion are outside that live timer.

**Microsecond computation is not microsecond exchange latency.** Network transport, TLS, JSON parsing, Linux scheduling, and snapshot copies are outside the benchmark. libwebsockets/json-c may allocate on the transport path. This is ordinary Linux/Docker, not a hard real-time or colocated HFT system. CPU frequency, contention, interrupts, and page faults affect tail latency. A 1 ms setting is a requested cadence, not a scheduling guarantee.

The persistence queue has bounded capacity. A full queue or database error stops the paper engine; data is never silently overwritten in that queue. Its consumer owns database writes. An advisory lock prevents two active writers using the same database. The final snapshot is attempted on clean shutdown. An abrupt crash can lose queued, uncommitted snapshots (normally about one second; more during a database backlog). PostgreSQL is an audit store, not synchronous durability for every decision. Snapshot tables are sampled state, not a lossless exchange-event capture.

## Custom indicator suite

These are custom composites of common market-microstructure concepts, with transparent formulas. They are **research heuristics, not calibrated forecasts or proven new sources of alpha**.

For each decision, let `dt` be elapsed seconds, `mid=(ask+bid)/2`, and `r=10,000 × log(mid / previous_mid)` in basis points. An EWMA with base coefficient `a` uses `a(dt)=1-(1-a)^dt`.

The current version is `pulse-multiwindow-v2`. It combines subsecond measurements with multi-second confirmation; it does not attempt to predict microsecond price changes.

1. **Event Flow Agreement** uses exponentially decayed buy/sell volume at **0.5-second and 3-second half-lives**. A trade contributes its actual quantity once; between trades both sides decay by `2^(-dt/half_life)`. Each balance is `(buy-sell)/(buy+sell)`. Agreement is the smaller magnitude with the common sign, or zero when signs differ. Empty timer ticks do not inject zero-volume opinions. The same timestamped trade stream produces the same flow values at matching observation times regardless of decision cadence. No new entries are allowed if the most recent trade is older than 3 seconds.
2. **Quote Response** uses changes in successive observed best bid/ask prices and quantities. Bid contribution is `I(new_bid>=old_bid)*new_bid_qty - I(new_bid<=old_bid)*old_bid_qty`; ask contribution is analogous with reversed price comparisons. Divide bid-minus-ask by the sum of old/new top quantities, producing impulse `u`. Accumulate signed `u` and `abs(u)` with a **1-second half-life**, then output `signed_sum/(1+absolute_sum)`. It is a sampled BBO response proxy, not a reconstruction of full-depth order flow or proof of cancellations/trades.
3. **Persistent Microprice** starts with `(bid_qty-ask_qty)/(bid_qty+ask_qty) * spread_bps/2`. Smooth it at **0.5-second and 3-second half-lives**. The score contribution is `clamp((fast+slow)/(spread_bps+.01),-1,1) * exp(-quote_age_seconds)`. Older quotes have less influence; the existing hard stale-data limit still applies.
4. **Drift Agreement** compares the original EWMA of `r/dt` (base coefficient 0.20) with a slower EWMA using a **15-second time constant**. Use the common sign and smaller magnitude, or zero on disagreement. Its normalized value is `tanh(agreed_drift/(volatility+.1))`. Fast and slow price EWMAs retain base coefficients 0.40 and 0.08; one-second variance remains EWMA of `r²/dt`, coefficient 0.10.
5. **Cost Coverage** combines these signals: `score=.30*tanh(trend_bps/(volatility+1))+.25*active_flow_agreement+.15*quote_response+.15*micro_signal+.15*drift_agreement`. The uncalibrated gross proxy is `max(agreed_drift,0)*20*max(score,0) + max(min(fast_micro,slow_micro),0)*quote_freshness`. Round-trip cost is `2*fee_bps+2*slippage_bps+spread_bps`; coverage is gross proxy divided by this cost, and net proxy subtracts it.

Entries require both drift estimates positive, flow agreement above 0.10 with a trade no older than 3 seconds, positive microprice contribution, quote response above -0.15, score above 0.35, and net proxy above `EDGE_BUFFER_BPS`. Warmup, spread, freshness, cash, cooldown, and drawdown checks still apply. The weights, smoothing scales, and 20-second continuation multiplier are research assumptions, not optimized or validated profitability parameters. A positive proxy alone is not evidence of positive expected return.

A [two-minute live-feed timing study](reports/market-timescales.md) supports the **100 ms default decision cadence** on this EC2 setup, with subsecond/multi-second indicator smoothing. It does not establish an optimal trading horizon. Repeat the study with `node scripts/profile_feed.mjs --seconds 120` (Node 22+; research helper only, not a production service dependency).

Kraken's reviewed [spot fee schedule](https://www.kraken.com/pro/fees) listed entry-tier taker fees of **0.80% per side** on December 19, 2026. The default `TAKER_FEE_BPS=80` reflects that. Set the actual fee for your account/pair; do not reduce fees simply to manufacture positive tests. At retail fees, most seconds-scale signals will correctly result in **no trade**. Costs and available liquidity may make this strategy unprofitable.

## Paper execution and risk

The [database investigation](reports/database-findings-2026-12-19.md) explains why recorded BTC/ETH moves did not clear basic-tier trading costs. New **research-only** breakout/recovery indicators use each asset's own 30-second volatility, directional efficiency, 60-second breakout level and 120-second range. Their values and candidate counts appear in the dashboard; `research_candidate` events are persisted. They **do not submit orders**: their tested 30/120-second outcomes were negative after costs, so they were not promoted into the production entry policy. `strategy_version` stays `pulse-multiwindow-v2`, with `opportunity_version=volatility-opportunities-v1` identifying the research extension. Full formulas and the reproducible audit commands are in the investigation.

- Long-only BTC/USD and ETH/USD, shared USD cash, no leverage, one position per asset.
- A signal queues a simulated market order. It executes on a later decision after `FILL_LATENCY_MS`, and only against a quote timestamp newer than the signal. Entry conditions are rechecked at execution.
- Buys cross the ask plus slippage; sells cross the bid minus slippage. Both sides pay the configured taker fee. The fill size is capped at 10% of the displayed best-quote quantity. Exits may fill partially and continue on later fresh quotes. This is a simple participation model, not a queue-position or full-depth simulator.
- Entry quantity is capped by available cash, `MAX_POSITION_USD`, and equity risk budget divided by stop distance plus round-trip fees, slippage, and current spread. Risk budget is an estimate, not a guaranteed maximum loss. Entries use eight decimal places and a $5 simulation minimum, not exchange-verified order constraints.
- Stop loss, take profit, maximum holding time, and signal reversal trigger exits. Session peak-to-trough liquidation-equity drawdown permanently halts new entries and requests exits for that session.
- Quotes that are stale, crossed, invalid, too far in the future, or out of timestamp order cannot trigger fills. Lost connections cancel pending orders and reset indicator warmup. Stale positions remain marked on the last quote and cannot be exited until fresh data returns. Gaps can exceed the intended stop or risk limit.
- Equity equals cash plus inventory valued at bid minus estimated exit fees/slippage. Net P&L includes those exit estimates. Realized P&L includes allocated entry and exit fees. Closed-trade win rate and profit factor count completed round trips, not partial fills.

Default settings and supported environment variables are in [.env.example](.env.example). The configuration is validated and saved with each session.

## Replay and validation

The replay path shares the C trading engine. It consumes timestamp-ordered CSV rows; rows at the same timestamp are applied together before a decision. It rejects malformed data, duplicate market rows per timestamp, and timestamps moving backward. It never uses a subsequent row to fill an earlier signal. Replay mode is offline and does not start HTTP or connect to PostgreSQL.

```csv
timestamp_ms,symbol,bid,ask,bid_qty,ask_qty,buy_volume,sell_volume
1700000000000,BTC/USD,90000,90000.10,1.5,2.1,0.03,0.02
1700000000000,ETH/USD,3000,3000.01,10,12,0.5,0.2
```

Volumes must cover only the interval since the preceding sample. Use consistently sampled quote/trade data at your intended cadence; slower data cannot substantiate faster fills. Candle bars are not sufficient for second-level execution validation.

```sh
python3 scripts/make_fixture.py > /tmp/pulse-synthetic.csv
docker compose run --rm --no-deps -v /tmp/pulse-synthetic.csv:/data/ticks.csv:ro trader --replay /data/ticks.csv
```

The JSON report retains open positions at liquidation value at the end; it does not invent a closing fill. The included synthetic fixtures exercise functionality only. To assess profitability, collect representative subsecond quote/trade data, hold back chronological test periods, include sideways/high-volatility/gap regimes, measure performance at actual costs with more adverse fill assumptions, and forward paper-trade the fixed parameters. This repository contains **no claimed profitable historical result** or automatic parameter search.

## Build and test

Debian/Ubuntu dependencies:

```sh
sudo apt-get install build-essential pkg-config libwebsockets-dev libjson-c-dev libpq-dev libmicrohttpd-dev
make all test test-feed test-persistence bench
make sanitize
python3 tests/test_replay.py ./build/cryptod
python3 tests/test_database_audit.py
python3 tests/test_opportunity_scan.py ./build/opportunity_scan
```

The core tests and benchmark need only a C11 compiler and libm. Full service/feed tests need the listed libraries. The Docker build runs the core/feed tests and benchmark. To run sanitizers in its build environment:

```sh
docker build --target builder -t kraken-pulse-build .
docker run --rm kraken-pulse-build make sanitize
python3 tests/integration.py
```

The integration test uses the `kraken-pulse-build` image and creates temporary Docker containers/network to check actual PostgreSQL writes and database-loss recovery. It leaves the primary Compose stack untouched and cleans up its test resources. `tests/browser.cjs` is an optional Playwright test for dashboard interactions and responsive rendering; install Playwright separately and expose it with `NODE_PATH` if it is not a local dependency.

Tests cover delayed execution, quote freshness, partial-exit accounting, fees, risk halts, timestamp and numeric validation, elapsed-time warmup, bounded rings, feed parsing, trade deduplication, concurrent queue ownership, queue overflow, persistence failure signals, and replay causality. No historical profitability inference follows from passing correctness tests.

## Dashboard, API, and data

The C HTTP server serves a dependency-free HTML/CSS/JavaScript dashboard, refreshing once per second. It shows equity, net/realized/unrealized P&L, fees, win rate, drawdown, compute latency, queue depth, market indicators, entry gates, open inventory, fills, events, and historical sessions. Charts show the latest five minutes; the UI shows the latest 128 fills/events. CSV export exports the displayed recent fills. The full recorded ledger remains queryable in PostgreSQL.

| Endpoint | Response |
|---|---|
| `GET /api/state` | Current in-memory session snapshot and recent history |
| `GET /api/sessions` | Most recent 50 persisted sessions |
| `GET /api/session?id=1` | Saved session snapshot and final 300 persisted samples |
| `GET /healthz` | Process/storage health; this is not market-data readiness |

All HTTP endpoints are read-only. The dashboard has no authentication: restrict EC2 inbound access to your public IP, or use a loopback binding with an SSH tunnel. Check `connected`, `exchange_online`, per-market `fresh`, and timestamps for actual feed readiness. A stale quote does not necessarily mean the socket has disconnected.

Database schema: [db/schema.sql](db/schema.sql). Tables are `sessions`, `samples`, `fills`, and `events`, indexed by session and sequence/time. Every session's latest snapshot and configuration are retained. There is no automatic database retention policy; at one sample/second the sample table grows continuously. Establish a backup/retention schedule for long-running research.

```sh
docker compose exec postgres psql -U pulse -d pulse -c "SELECT id,mode,status,latest->>'net_pnl' FROM sessions;"
```

Source map: `src/engine.c` strategy/accounting, `src/feed.c` public Kraken transport, `src/persistence.c` bounded asynchronous queue, `src/db.c` ledger, `src/http.c` HTTP, `src/state.c` serialization, `src/main.c` lifecycle/replay, `web/` dashboard.

Kraken protocol references: [ticker v2](https://docs.kraken.com/api/docs/websocket-v2/ticker/) and [trade v2](https://docs.kraken.com/api/docs/websocket-v2/trade/). No private API keys are needed.
