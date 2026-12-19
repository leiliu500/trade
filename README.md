# Meridian

Meridian is a C11 simulator for Kraken's USD linear Bitcoin and Ethereum perpetuals. It uses public market data, needs no exchange credentials, and has no exchange order interface. Options have a separate read-only analytics path.

## First measured result

On December 19, 2026, a Kraken public stream captured from 07:26:17.799 to 07:38:17.322 UTC produced 461,431 messages. Replaying them in receipt order with the defaults below gave these results.

| Contract | Closed trades | Net USD including funding | Ending position |
|---|---:|---:|---:|
| PF_XBTUSD | 0 | 0.00 | Flat |
| PF_ETHUSD | 2 | −5.21 | Flat |

The ETH long hit its time limit and lost about $0.84. The short hit its stop and lost about $4.38. Total fees were $1.99944 and net funding was −$0.00038. The projected response did not cover costs. This short engineering sample provides no evidence of profitability. It was inspected during development and is unsuitable as an independent validation set. See [the complete result and input digests](checks/replay-results.json). The engine also reports hypothetical observations separately from trades.

## Run

Docker Compose v2 is required. On a fresh installation generate a private database password once, in the project root.

```sh
umask 077
openssl rand -hex 32 | sed 's/^/LEDGER_PASSWORD=/' > .env
docker-compose up -d --build
docker-compose ps
```

Keep the existing .env when restarting an installation. The PostgreSQL volume keeps its original password. The dashboard is served on [port 3001](http://localhost:3001/). Its unauthenticated HTTP interface supports GET only. The API exposes /api/state for the last committed account and recent events, /api/options for the latest valid chain and /healthz for storage readiness. The online and per-market ready fields report market readiness separately. PostgreSQL is internal to the Compose network.

Each launch starts a **fresh paper account**. Prior runs remain in PostgreSQL, including their final positions and valuations. Restarting does not create closing fills or carry positions over. The desk has no automatic restart, so a failure cannot silently reset a risk halt. To stop use `docker-compose down`. To inspect results use

```sh
docker-compose exec -T ledger psql -U meridian -d meridian -c "SELECT id,status,snapshot->>'pnl' AS net_usd FROM runs ORDER BY id DESC"
docker-compose exec -T ledger psql -U meridian -d meridian -c "SELECT run,sequence,detail FROM journal ORDER BY run DESC,sequence DESC LIMIT 20"
```

## Data and decisions

- [Unified WebSocket](https://docs.kraken.com/exchange/api-reference/unified-websocket) supplies depth 10, trades and hourly funding references. Each book update applies all changes before truncation and [CRC32 validation](https://docs.kraken.com/exchange/guides/websockets/book-checksum-v2). Invalid books trigger reconnection. The two contracts currently use decimal power-of-ten ticks and lots. A size or tick change stops the process for review.
- The REST worker loads [instrument specifications](https://futures.kraken.com/derivatives/api/v3/instruments) hourly. New positions require active specifications younger than three hours, an online exchange, current funding and mark and book ages under four seconds. Missing data cancels new entries. A sustained market interruption requests an exit when depth is available again.
- The strategy runs independently per contract. Every event updates signed taker volume over the current and four preceding UTC seconds, and a five-level depth imbalance weighted by inverse level rank. Once a second it samples a 15-second impulse, the signed displacement divided by total absolute price travel, and a trailing minute's range. There is a 60-second warmup.
- A setup needs a spread at most 3 bp, a trade within 1.8 seconds, at least two lots, at least the previous minute's average five-second volume, 50% signed flow imbalance, 10% depth imbalance, a 2 bp impulse and a 0.45 directional efficiency in agreement. Entry also requires range at least 1.25 times the cost estimate. The estimate includes spread, two fees, slippage, a rounding allowance and unfavorable funding over three minutes. Recent range is a feasibility check, not an expected return.
- A separate one-lot probe observes the 60-second net return of confirmed pressure setups before the range check. It uses subsequent depth on both legs, avoids funding rollovers and times out after two seconds of extra delay. It never changes the wallet. The first twelve observations form a simple mean, followed by an exponential moving average with weight 1/12. A nonpositive value after at least twelve observations pauses that instrument's entries while observations continue. Initial paper trades can lose money before that evidence is available.
- The engine targets a 45 bp move and requests exits at a 24 bp loss, a 12 bp reversal after a gain of at least 24 bp, opposing confirmation, or 180 seconds. The cooldown after closing is 45 seconds. Gaps and depth limits can increase actual losses.

## Execution and risk

All configurable defaults appear in [.env.example](.env.example). Fees are in basis points per side. The 5 bp taker assumption follows the [Kraken Pro futures schedule](https://www.kraken.com/pro/fees). The simulator applies an additional 1 bp of adverse slippage with adverse tick rounding. It waits for an exchange book timestamp at least 120 ms after the local signal, which conservatively includes transit time and clock skew. Orders can take up to 10% of displayed size per level and round down to whole lots. Exits can fill over several updates. There is no queue-priority or exchange matching simulation.

The account starts with $10,000 of USD collateral, a $1,000 position cap, 2× maximum entry leverage, a 0.2% sizing risk budget and a 3% peak-to-trough drawdown halt. These are simulation settings. Positive units are long and negative units are short. Opening deducts the fee and reserves margin. Closing credits signed price P&L minus the exit fee. Realized returns allocate entry fees proportionally. Exit equity estimates the remainder beyond visible liquidity at the last displayed price with modeled costs. It can overestimate a real exit.

Margin equity uses exchange marks plus unsettled funding. The engine applies the generic published margin band by marked position notional and reserves at least notional divided by the leverage cap. Maintenance breach halts the account and schedules a full unwind with an additional charge of half the base maintenance percentage. This simplified model omits region-specific tiers, partial exchange liquidation rules and insurance mechanisms. [Kraken contract details](https://support.kraken.com/articles/4844359082772-linear-multi-collateral-derivatives-contract-specifications) and [fee mechanics](https://support.kraken.com/articles/360048917612-fee-schedule) describe the underlying venue.

Funding accrues as negative signed units times the absolute USD hourly rate times elapsed hours. It settles hourly and on reductions. A missing rate interval flags incomplete accounting and halts entries. A late rollover update can fill the interval from the hour boundary.

The options worker joins [public option tickers](https://futures.kraken.com/derivatives/api/v3/tickers?contractType=options) to [listed contracts](https://futures.kraken.com/derivatives/api/v3/instruments?contractType=options) every minute. Only unexpired BTC and ETH contracts with usable marks are displayed. Near-ATM IV averages available IVs at the nearest strike for that expiry. Missing fields remain null. Marks provide reference values. [Firm RFQ offers require private access](https://docs.kraken.com/exchange/api-reference/unified-ws/quotes).

## Verification

```sh
docker build --target compile -t meridian-tests .
docker run --rm meridian-tests make sanitize
node checks/browser.cjs
```

The image build runs accounting, data validation, funding and risk tests. The optional browser check needs Playwright with Chromium and a running service. To replay a new public sample, use Node 22+ for capture and keep the contemporaneous contract file alongside it.

```sh
curl -fsS https://futures.kraken.com/derivatives/api/v3/instruments -o /tmp/contracts.json
node checks/capture.mjs /tmp/session.ndjson 720
docker run --rm --network none -v /tmp/contracts.json:/contracts:ro -v /tmp/session.ndjson:/session:ro meridian-desk --replay /contracts /session
```

The replay consumes receipt milliseconds followed by raw WebSocket JSON, including decimal precision. It uses fixed contract specifications, processes one message at a time and marks any open position at the end. It has no independent idle timer or REST refresh. Live results can differ during gaps. A longer forward test should compare net returns and drawdowns on new quiet and volatile periods, with the rules frozen and multiple delay and slippage scenarios.

## Runtime

The C loop stores both books and rolling windows in fixed memory. The timing histogram covers the local decision and risk computation only. It excludes transport, JSON decoding, checksum validation, scheduling and simulated order latency. An asynchronous queue holds 32 account snapshots and the event ring holds 128 entries. A failed write or an overflow stops the service. A hard crash can lose uncommitted updates.

PostgreSQL persists the latest run snapshot and new events in one transaction roughly once a second. Detailed observations are recorded every five seconds and on events, with seven days retained. Full options snapshots are kept for three days. Run summaries and journal events are retained indefinitely. The five-minute equity curve is cached in the service.
