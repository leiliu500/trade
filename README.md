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

Checkpoints are versioned native C structures. Version 7 explicitly migrates to version 8 on the same ABI, retaining the account, positions, historical counters, and risk state while starting new research windows. Other versions or architectures require an explicit migration. A changed capital/cost configuration rejects restoration. Current positions, research windows, exploration losses, approved AI policies and their expiry deadlines survive restart. Historical positions remain labeled as legacy, without invented policy provenance. Market data and positions are revalidated on reconnect. The PostgreSQL volume is durable; schedule backups and retention according to deployment needs. Raw recording is unbounded on disk, bounded in memory; monitor disk usage and archive/prune captures before it fills.

## Agents, skills, tools, knowledge, memory

Each deterministic specialist operates independent BTC/ETH/SOL policy transformations. One combined champion paper account contains all four agents. Two shadow variants per agent have separate simulated positions and outcomes; they do not inflate champion P&L or consume its capital.

| Market | Original experimental indicators | Policy behavior |
|---|---|---|
| BTC | Liquidity-weighted impulse, pressure absorption, elastic displacement | Trend confirmation, pressure response, slower reversion; 15-minute maximum hold |
| ETH | BTC-relative impulse, absorption of the relative residual, relative elasticity | ETH-specific signals with independent fallback if BTC is stale; 10-minute maximum hold |
| SOL | Flow exhaustion, impulse-adjusted absorption, exhaustion-scaled stretch | Greater flow weight, wider price stops/targets, 5-minute maximum hold |

These are hypotheses, not claims of scientific novelty or proven edge. See `knowledge/markets.md` for formulas and coefficients and `src/engine.c` for the implementation.

- `skills/deterministic.md` describes the deterministic tool pipeline.
- `skills/ai-policy.md` is loaded as the AI system instruction.
- `knowledge/markets.md` is loaded into each AI review.
- Tools `market_snapshot`, `execution_memory`, and `propose_asset_policy` are fixed runtime orchestration steps. The model does not execute arbitrary shell commands or select unrestricted tools.
- PostgreSQL completed-trade memory, previous policy reviews, per-asset/agent aggregates, current weights, and current statistics supply feedback. The AI selects three nonnegative strategy weights summing to one **separately for each asset**. It cannot alter size, costs, drawdown limits, or source code.

`gpt-6.1-terra` is the initial cost/latency-oriented review model, not a verified predictor of market returns. The Responses API uses strict structured output plus independent C validation. Reviews run about every 10 minutes when no frozen AI trial is active, capped at 1,500 output tokens and 45 seconds per request. A proposal must stage within 20 minutes, then has up to 24 hours to qualify in prospective shadow trading. Approved weights expire after 24 hours. Reviews cannot overwrite active trials. Trade memory is read in one consistent PostgreSQL snapshot; any failed memory query aborts the review instead of silently supplying empty history. Authentication, model, parsing, or timeout failures leave deterministic agents running. The AI agent stops new entries after expiry; its existing positions remain managed. Token counts and failures are visible. Trading P&L excludes AI/hosting expense; include those before assessing business profitability.

## Execution and learning

Defaults: $10,000 paper capital, up to $500 per position, at most one champion owner per asset, aggregate gross exposure no larger than equity, and a latched 2% peak-to-current portfolio drawdown limit. No leveraged sizing or automatic risk-reset. At entry, size is reduced to at most 10% of displayed opposite-side liquidity, with a $25 simulation minimum. The common allocator selects one eligible champion agent for each asset; shadow trials remain independent counterfactuals. Any overlapping legacy positions must settle before a new champion allocation.

Entry eligibility uses asset-specific signal thresholds and empirical cost-adjusted forward markouts. With at least 30 non-overlapping samples in the current asset/agent/side/strength bucket, a positive mean minus one standard error permits the configured maximum size. Otherwise eligible signals use exploratory positions capped at $50 at default capital, paced five minutes after that agent's last close. A separate $25 cumulative exploration-loss budget limits this activity; passive observations and shadow trials continue when that budget is exhausted. Estimates retain the latest 64 samples and subtract bid/ask crossing, fees, slippage and conservative funding; they are horizon returns, not proof of actual stop/target strategy expectancy. Hard validity, spread, liquidity, risk, and warmup checks remain. The dashboard shows every skip category. There is no force-trade fallback and no win-rate target. Paper fills wait at least 75 ms and use the next valid quote, actual spread, configured taker fees, and adverse slippage. Stops can gap past their thresholds. Signal exits include cost-aware holding discipline. Funding is estimated conservatively when the stream lacks settlement data. No maker-fill optimism, liquidation model, or real account reconciliation is claimed.

Self-improvement is a bounded recursive loop: observe outcomes → compare prospective shadow variants → promote a stronger threshold while flat → spawn nearby variants → roll back after excessive evaluation losses. Initial evaluation needs at least one hour and 30 closed trades in a candidate lane. A profitable candidate can replace an inactive incumbent without requiring the incumbent to manufacture trades. Completed candidate cohorts pause new entries until existing positions settle, preventing constant re-entry from starving evaluation. Each asset has independent thresholds, policy versions, trial IDs, and evaluation drawdown. Promotion requires a positive mean bps return minus two standard errors above the comparator mean, positive candidate net P&L, and bounded evaluation-window marked drawdown. Window resets preserve lifetime history. AI lane 1 tests frozen candidate weights against lane 2's frozen incumbent weights; schema validation alone cannot activate them. This approximate screening criterion is not a statistical guarantee; correlated trades and selection bias remain. The system cannot rewrite its own code or weaken risk limits. Low activity is observable, not hidden by relaxing safety rules.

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

The Docker build runs unit and AddressSanitizer/UndefinedBehaviorSanitizer checks. `build/test-pg` requires `FLUX_TEST_DATABASE_URL` targeting the isolated `flux_test` database; it verifies legacy numeric lane compatibility, query failures, memory recovery, and migration of a restored production checkpoint. `tests/browser.cjs` optionally uses an installed Playwright package (`NODE_PATH` or normal module resolution) to check desktop/mobile rendering. The local benchmark measures in-memory quote processing only. The dashboard separately reports parser and decision time, observed quote cadence, and simulated intent-to-fill delay. Public network, feed publication, serialization, scheduling, venue acknowledgement, and fill latency are separate constraints.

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
