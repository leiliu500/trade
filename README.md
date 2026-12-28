# Current deployment: NOVA crypto + SPY/QQQ options

The existing Docker service, PostgreSQL database and port-3001 dashboard run the C17 NOVA engine. Kraken perpetual futures and Alpaca IEX/indicative options feed independent deterministic and AI policies. Execution is **local paper simulation**. Indicative option quotes are modified and option trades delayed. Profitability is unproven.

Run `docker-compose up -d --build system research` for the dashboard and the separate [C17 research worker](nova/research/README.md). The [Research tab](http://localhost:3001/#research) compares SPY, QQQ, BTC, ETH and SOL paper results over a common forward window.

The [California Lottery tab](http://localhost:3001/#lottery) uses [three independent C17 modules](nova/lottery/README.md) for Mega Millions, Powerball and SuperLotto Plus. The December 2026 study reproduces all 73 example lines.

See [NOVA setup, architecture, policies and validation](nova/README.md). Credentials belong in the untracked `.env` file (`ALPACA_API_KEY`, `ALPACA_API_SECRET`, `OPENAI_API_KEY`). The current Kraken/Alpaca ledger uses `nova_perp_*` tables. Earlier `flux_*` and `nova_*` histories remain in the same database.

The documentation below describes the **retained legacy FLUX engine**, not the current dashboard or execution policy. Its executable remains `/app/build/flux` for rollback.

---

# FLUX — C perpetual trading laboratory

A clean replacement for the previous system. The entire backend is C17: WebSocket ingestion, deterministic agents, AI orchestration, risk, simulated execution, PostgreSQL persistence, recording/replay, and the dashboard HTTP server. The browser uses plain HTML/CSS/JavaScript.

**Deployed mode: live Kraken data, paper execution. No real exchange orders are submitted. Positive trading expectancy has not been established.** The system does not guarantee profits or nanosecond exchange fills.

## Run

Set `OPENAI_API_KEY` and `POSTGRES_PASSWORD` in the untracked `.env` file. `OPENAI_MODEL=gpt-6.1-terra` and `KRAKEN_PROTOCOL=unified` are defaults.

```sh
docker-compose up -d --build
docker-compose ps
docker-compose logs --tail=50 system
```

Dashboard: http://18.145.50.118:3001/ . Read-only endpoints: `/api/state`, `/api/events`, `/api/equity`, `/api/reviews`, `/health`. The dashboard is public at the user's requested address; it exposes paper performance, not credentials or write controls. `/health` returns 503 when any required market lacks fresh quotes, persistence has failed, or enabled AI memory is missing, failed, or stale.

For native builds install GCC, make, pkg-config, libwebsockets, libcurl, json-c, and libpq development packages. Start with `FLUX_DATABASE_URL` set to your PostgreSQL connection string, `PORT=8080`, and `./build/flux paper`. Never put secrets in command history; use your secret manager/environment loader.

## Architecture

```mermaid
flowchart LR
  K[Kraken Unified WebSocket] --> P[C JSON adapter]
  P --> M[In-memory BTC / ETH / SOL state]
  M --> D[Three deterministic specialist agents]
  M --> A[AI policy pilot executor]
  D --> R[In-memory risk and paper broker]
  A --> R
  R --> Q[Bounded atomic event queue]
  P --> C[Bounded capture queue]
  Q --> W[Persistence worker]
  C --> W
  W --> PG[(PostgreSQL)]
  M --> S[Periodic memory snapshot]
  S --> H[C dashboard server]
  PG --> H
  S --> AI[Independent C AI worker]
  PG --> AI
  AI --> V[Validate bounded asset policies]
  V --> T[Frozen per-asset shadow trials]
  T --> A
```

Market decisions never execute SQL, HTTP requests, or heap allocations. JSON parsing and WebSocket/TLS operate outside the measured engine function and may allocate. The event-loop thread owns the engine; other threads read periodic snapshots. Single-producer/single-consumer queues use C11 acquire/release atomics. No lock, AI call, SQL query, or disk write exists inside `engine_quote`. Snapshot publication takes a short mutex outside that function every 500 ms; the HTTP thread only copies the snapshot under that mutex.

PostgreSQL stores `flux_events`, `flux_market_events`, `flux_checkpoint`, `flux_equity`, and `flux_reviews`. A session advisory lock prevents two engines from writing the same account. Events through a published watermark and their checkpoint commit together. On database failure new entries stop; existing positions exit on the next valid quote. A database outage requires a process restart; the system does not silently create a new account. A process crash can lose the uncommitted interval (nominally up to 500 ms plus database lag); this is suitable for paper trading, **not** a replacement for exchange reconciliation.

Checkpoints are versioned native C structures. Versions 7, 8 and 9 explicitly migrate to version 10 on the same ABI, retaining the account, positions, historical counters, and risk state while starting new research windows. Other versions or architectures require an explicit migration. A changed capital/cost configuration rejects restoration. Current positions, research windows, exploration losses, per-asset allowances and renewal deadlines, approved AI policies and their expiry deadlines survive restart. Historical positions remain labeled as legacy, without invented policy provenance. Market data and positions are revalidated on reconnect. The PostgreSQL volume is durable; schedule backups and retention according to deployment needs. Raw recording is unbounded on disk, bounded in memory; monitor disk usage and archive/prune captures before it fills.

## Agents, skills, tools, knowledge, memory

Each deterministic specialist operates independent BTC/ETH/SOL policy transformations. One combined champion paper account contains all four agents. Two shadow variants per agent have separate simulated positions and outcomes; they do not inflate champion P&L or consume its capital.

| Market | Original experimental indicators | Policy behavior |
|---|---|---|
| BTC | Liquidity-weighted impulse, pressure absorption, elastic displacement | Trend confirmation, pressure response, slower reversion; 15-minute maximum hold |
| ETH | ETH-only impulse, persistent liquidity, local elasticity | No BTC dependency; independent ETH features and outcomes; baseline 10-minute maximum hold |
| SOL | Flow exhaustion, impulse-adjusted absorption, exhaustion-scaled stretch | Greater flow weight, wider price stops/targets, 5-minute maximum hold |

These are hypotheses, not claims of scientific novelty or proven edge. See `knowledge/markets.md` for formulas and coefficients and `src/engine.c` for the implementation.

- `skills/deterministic.md` describes the deterministic tool pipeline.
- `skills/ai-policy.md` is loaded as the common AI instruction; each model request receives only one asset.
- `knowledge/btc.md`, `knowledge/eth.md`, and `knowledge/sol.md` supply separate asset knowledge. `knowledge/markets.md` documents the common execution model.
- Tools `market_snapshot`, `execution_memory`, and `propose_asset_policy` are fixed runtime orchestration steps. The model does not execute arbitrary shell commands or select unrestricted tools.
- PostgreSQL completed-trade memory, previous policy reviews, per-asset/agent aggregates, current weights, and current statistics supply feedback. The AI selects three nonnegative strategy weights summing to one **separately for each asset**, using separate requests containing only that asset's market, trials, recent trades, performance and reviews. Each proposal stages independently; another asset's open position or active trial does not block it. It cannot alter size, costs, drawdown limits, or source code.

`gpt-6.1-terra` is the initial cost/latency-oriented review model, not a verified predictor of market returns. The Responses API uses strict structured output plus independent C validation. Reviews run independently about every 10 minutes per asset when that asset has no frozen AI trial, capped at 1,500 output tokens and 45 seconds per request. A proposal must stage within 20 minutes, then has up to 24 hours to qualify in prospective shadow trading. Approved weights expire after 24 hours. Reviews cannot overwrite active trials. Trade memory is read in one consistent PostgreSQL snapshot; any failed memory query aborts the review instead of silently supplying empty history. Authentication, model, parsing, or timeout failures leave deterministic agents running. The AI agent stops new entries after expiry; its existing positions remain managed. Token counts and failures are visible. Trading P&L excludes AI/hosting expense; include those before assessing business profitability.

## Execution and learning

Defaults: $10,000 paper capital, up to $500 per position, at most one champion owner per asset, aggregate gross exposure no larger than equity, and a latched 2% peak-to-current portfolio drawdown limit. No leveraged sizing or automatic risk-reset. At entry, size is reduced to at most 10% of displayed opposite-side liquidity, with a $25 simulation minimum. The common allocator selects one eligible champion agent for each asset; shadow trials remain independent counterfactuals. Any overlapping legacy positions must settle before a new champion allocation.

Entry eligibility uses asset-specific signal thresholds and calibration from actual completed shadow executions. With at least 30 sequential outcomes and a mean minus two standard errors above 2 bps, the configured maximum size becomes eligible. A side/strength bucket is used when it has 30 outcomes; otherwise the policy's overall outcome pool is used. Old fixed-horizon markout labels cannot authorize size. Otherwise eligible signals use exploratory positions capped at $50 at default capital, paced five minutes after that agent's last close. Each asset has a separate exploration-loss allowance of 0.05% of initial capital ($5 at the default $10,000), renewed in fixed 24-hour periods anchored at activation. Current-period loss spending and renewal deadlines survive restarts. Unused allowance does not accumulate; wins do not replenish spending. The old lifetime loss counter remains intact as history and no longer imposes a permanent entry cutoff. The total portfolio drawdown stop remains latched across renewals. Shadow trading continues when an asset spends its allowance. An already-open trade can close beyond the allowance after a gap; the allowance blocks new exploratory entries and is not a guaranteed maximum realized loss. Calibration retains the latest 64 outcomes per pool, excludes forced replay/risk liquidations and expires after 24 hours without an observed close. Hard validity, spread, liquidity, risk, and warmup checks remain. The dashboard shows every skip category. There is no force-trade fallback and no win-rate target. Paper fills wait at least 75 ms and use the next valid quote, actual spread, configured taker fees, and adverse slippage. Stops can gap past their thresholds. Signal exits include cost-aware holding discipline. Funding is estimated conservatively when the stream lacks settlement data. No maker-fill optimism, liquidation model, or real account reconciliation is claimed.

Self-improvement tests a fixed registry of local policies: baseline, quantity-weighted flow with persistent liquidity, and those features with patient exits. The patient variant extends the holding cap and profit target by 1.5x and disables the early signal-reversal exit; protective stops remain unchanged. Each agent/asset has its own candidate, incumbent, calibration and phase. The control and candidate use the same threshold, so the trial measures policy changes rather than different filtering intensity.

A candidate first passes discovery, then a separate prospective validation window. Both require at least one hour, 30 candidate exits, positive net return, bounded evaluation drawdown and a two-standard-error margin exceeding the frozen control by 2 bps (and exceeding 2 bps in absolute terms). A nonempty control needs at least ten exits; an inactive control is compared with zero. Cohorts settle before evaluation. Candidate outcomes are correlated, so this is approximate screening, not a statistical guarantee. No candidate is promoted merely by being deployed.

A promoted deterministic policy rolls back while flat if its champion outcomes lose more than 0.2% of starting capital, or average below -2 bps after 30 closes. The portfolio's original risk stop remains authoritative. AI reviews freeze their own asset's underlying policy versions, use separate trials, and cannot rewrite code or weaken risk. Database migration retains account history and open positions, initializes only newly introduced state. Version 9 policy trials and calibration remain intact when migrating to version 10, which adds the renewable allowance ledger.


## Verification and replay

```sh
make test
make sanitize
make bench
# Check actual trade-memory queries without a model call:
docker-compose exec -T system /app/build/flux memory-check
# Export captured packets without exposing credentials:
docker-compose exec -T system /app/build/flux export /tmp/session.jsonl
# Replay the captured session offline, without AI API requests:
docker-compose exec -T system /app/build/flux replay /tmp/session.jsonl
```

The replay runs the same parsing, indicators, sizing, exits, and accounting. It force-closes positions at the last recorded valid quotes to mark the end of the sample. It does not recreate historical AI responses, so the AI lane is disabled in offline replay. Trade snapshots are excluded from live flow. Capture drops are exposed; a recording with gaps is not valid evidence for profitability. Live captures are required for empirical evaluation; synthetic tests establish correctness only.

The Docker build runs unit and AddressSanitizer/UndefinedBehaviorSanitizer checks, including independent-asset feature/context tests, actual broker-to-calibration reconciliation, discovery/validation separation and checkpoint migration. `build/test-pg` requires `FLUX_TEST_DATABASE_URL` targeting the isolated `flux_test` database; it verifies legacy numeric lane compatibility, query failures, memory recovery, and migration of a restored production checkpoint. `tests/browser.cjs` optionally uses an installed Playwright package (`NODE_PATH` or normal module resolution) to check desktop/mobile rendering. The local benchmark measures in-memory quote processing only. The dashboard separately reports parser and decision time, observed quote cadence, and simulated intent-to-fill delay. Public network, feed publication, serialization, scheduling, venue acknowledgement, and fill latency are separate constraints.

Before real-money execution, the missing work includes a private Kraken order adapter, instrument precision/minimum validation, authenticated order/fill/position reconciliation, exchange-side dead-man protection, operational credentials, explicit user capital/leverage/loss limits, and sufficient forward evidence after all costs. `live` is intentionally rejected by the executable.

## Previous system and references

Old source was archived in `archives/restart-20261221T063500Z/source.tar.gz`; the previous tracked version is Git commit `9ff2c63`. Original credentials and historical data volumes were retained. The old services can be restored from that archive without deleting the new PostgreSQL volume.

Official integration references consulted on 2026-12-21:
- [Kraken Unified WebSocket](https://docs.kraken.com/exchange/api-reference/unified-websocket)
- [Kraken ticker schema](https://docs.kraken.com/exchange/api-reference/unified-ws/ticker)
- [Kraken trade schema](https://docs.kraken.com/exchange/api-reference/unified-ws/trade)
- [OpenAI GPT-6.1 Terra](https://developers.openai.com/api/docs/models/gpt-6.1-terra)
- [Structured output](https://developers.openai.com/api/docs/guides/structured-outputs)

The default adapter uses Unified WebSocket; `KRAKEN_PROTOCOL=legacy` is a compatibility fallback. This implementation uses top-of-book ticker and trade channels, not a full L2 book. High-frequency market-making would require the latter and a substantially richer execution model.
