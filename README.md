# Meridian

Meridian is a C11 simulator for Kraken's USD linear Bitcoin and Ethereum perpetuals. It uses public market data, needs no exchange credentials, and has no exchange order interface. The dashboard compares six signals and tracks projected versus observed returns in paper trading.

## Baseline replay comparison

Two December 19, 2026 public Kraken streams were replayed in receipt order with the original pressure strategy and the fixed six-signal baseline. Both used $10,000 of simulated collateral, 5 bp fees per side, 1 bp slippage per side and a minimum 120 ms order delay. Both ended flat. Net P&L includes fees and funding.

| UTC start | Messages | Prior closed | Prior P&L | Baseline closed | Baseline P&L |
|---|---:|---:|---:|---:|---:|
| 07:26:17 | 461,431 | 2 ETH | −$5.21 | 0 | $0.00 |
| 07:48:32 | 548,979 | 1 BTC | −$3.03 | 1 BTC | −$3.03 |

On the first recording all four baseline orders lost confirmation before filling. In the second, one BTC long opened and exited at the time limit. Raising slippage to 2 bp per side and the delay to 250 ms resulted in zero baseline fills on either recording.

**The model has not demonstrated profitability.** Of six completed 30-second checks with positive net projections, all six lost money. These hypothetical checks include setups filtered out by other rules. The two short, nearby samples collected during development cannot establish a predictive advantage. See the [comparison, settings and input digests](checks/signals-replay.json) and [original baseline result](checks/replay-results.json). Raw streams are excluded from Git.

## Run

Docker Compose v2 is required. On a fresh installation generate a private database password once, in the project root.

```sh
umask 077
openssl rand -hex 32 | sed 's/^/LEDGER_PASSWORD=/' > .env
docker-compose up -d --build
docker-compose ps
```

Keep the existing .env when restarting an installation. The PostgreSQL volume keeps its original password. The dashboard is served on [port 3001](http://localhost:3001/). Its unauthenticated HTTP interface supports GET only. The API exposes /api/state for the last committed account, signal readings and recent events and /healthz for storage readiness. The online and per-market ready fields report market readiness separately. PostgreSQL is internal to the Compose network.

Each launch starts a **fresh paper account**. Prior runs remain in PostgreSQL, including their final positions and valuations. Restarting does not create closing fills or carry positions over. The desk has no automatic restart, so a failure cannot silently reset a risk halt. To stop use `docker-compose down`. To inspect results use

```sh
docker-compose exec -T ledger psql -U meridian -d meridian -c "SELECT id,status,snapshot->>'pnl' AS net_usd FROM runs ORDER BY id DESC"
docker-compose exec -T ledger psql -U meridian -d meridian -c "SELECT run,sequence,detail FROM journal ORDER BY run DESC,sequence DESC LIMIT 20"
```

## Independent BTC and ETH research

Open [Strategy research](http://localhost:3001/#research) to see which strategy is active, how much data has accumulated, the latest training result, and the last completed decision for each contract. At launch both contracts run the previously deployed `perpetual-flow-2` baseline. The new `adaptive-perpetuals-3` engine trains separately by contract. It can adopt a model on one while the other remains on baseline. Shared collateral, liquidation and account risk limits still apply.

### What the worker learns

A C thread with a separate PostgreSQL connection reads committed snapshots every 15 seconds. Starting after the 60-second warmup, a ready market contributes about one frame per second, even during periods with no trade. Each frame contains both ten-level books, timestamps, mark, funding, estimated cost, test size, baseline direction, eligibility and nine normalized inputs. Training and database operations stay outside the execution loop.

The inputs are signed flow, weighted depth, 15-second impulse divided by the larger of one basis point and the minute range, directional efficiency, depletion, impact in ticks, signed absorption, peer gap divided by 3 bp, and refill speed. Each is clipped to ±1. A missing optional input contributes zero. The strategy fits a linear combination and nine additional formulas. For each additional formula the worker picks one input as the interaction variable and generates products of every input with its magnitude. For example, flow can have a different effective weight when depth imbalance is large.

```text
predicted movement in bp = sum(x[j] * (weight[j] + abs(x[interaction]) * interaction_weight[j]))
```

Each fit uses ridge regression without an intercept, with a diagonal penalty of 0.02 times the number of labels. A label is the subsequent midpoint return in bp, capped at ±90 bp. Labels must finish inside training, with at most 1.5 seconds of overshoot, a fresh ending book and no gap longer than 2.5 seconds. Labels can overlap. They are not independent trades. At least 60 labels per horizon are required for a fit.

The search considers up to 180 configurations per contract, combining ten formula families, three horizons (30, 90 and 180 seconds), three extra entry buffers (0, 2 and 5 bp) and two stop scales (0.5 and 1.0). This is a bounded search over generated combinations of existing measurements. No new C code is generated or executed.

### Selection and paper activation

1. The first 3,600 samples train the model. Intermediate fits at 300, 900, 1,800 and 2,700 frames are previews. The final training fit freezes the coefficients and the contract specifications used for the comparison. Configurations with at least 12 completed trades rank ahead of less active ones. Within a group, training profit minus maximum drawdown in dollars determines rank. A quiet window may produce a zero-trade preview.
2. Only the winner can reach the later tests. It needs at least 300 labels, 12 completed training trades and positive profit after the drawdown deduction. A 7,200-frame batch spanning more than 2.5 hours is rejected for poor coverage.
3. The two subsequent blocks of 1,800 samples each are evaluated separately. In both, the winner must close at least four trades, remain below half the drawdown halt, and earn more than the better of zero and the baseline, plus 2 bp per trade on the maximum position value. This additional margin is a selection criterion. Fee and slippage assumptions already apply to fills.
4. A completed trial is saved before publication. A model is adopted only when its contract is flat with no order pending. A rejection returns that contract to the baseline when flat. Each trial consumes a distinct batch. The next one starts with the next available sample. An approved model expires three hours after its last test observation. Expiry prevents further model entries, and open trades retain their original stop, target and time limit. A restart starts a new account and a new research batch. Old results remain in PostgreSQL for audit.

Each score uses an isolated paper account and the live engine's depth walk, order delay, slippage, adverse rounding, fees, funding, margin, liquidation, cooldown and exit logic. The last part of each block is reserved for exits. An open position at the boundary, a gap over 2.5 seconds while exposed, a halt or incomplete funding invalidates that simulation. The sampled comparison can miss subsecond moves and can delay or cancel a fill differently from live execution. It also omits competition for collateral across contracts. A passed test is a paper experiment, with no guarantee of future returns.

### Active rules and audit

An adopted model takes direction from the signed prediction. It requires a recent trade, fresh usable depth, spread at most 3 bp, nonzero test size, no imminent funding rollover, and absorption below 0.8 in that direction. The prediction magnitude must exceed costs plus the selected buffer. Cost includes adverse funding for the selected holding period. Range must cover costs and the target must exceed costs. The stop is the 60-second price range times the selected scale, bounded to 10–24 bp. The target is twice that stop, capped at 45 bp. The risk budget uses this stop at entry. The original 30-second and 60-second observations continue to describe the baseline. Its recent-return pause applies to baseline decisions only.

The API exposes `markets[].research` for current progress, `last_trial` for the latest applied decision, `adaptive` for the current strategy, and `position_model` for an open position. Coefficients, test outcomes and active exit limits are included. For model-driven decisions, the ledger estimate shows the absolute predicted move minus the full threshold. CSV includes the model timestamp, predicted move and threshold as separate columns. No external AI API or exchange credentials are used.

`markets[].decision` reports the active strategy, current signal direction, account action,
baseline outcome pause, and per-contract counts of queued, cancelled, rejected and filled
entries. These counters survive feed reconnects and reset with each new paper account.
Exit fills can include partial reductions and are separate from completed round trips.
The existing `markets[].trades` field counts incoming exchange trades, not this account's executions.
Cancellation events name the gate that lost confirmation.

To audit the latest run directly from committed database records, including model promotions,
actual fills and blocking gates, run the read-only report below. Add `-v audit_run=4` to
inspect a specific historical run. Gate counts are sampled observations, not time percentages.

```sh
docker-compose exec -T ledger psql -U meridian -d meridian -P pager=off < checks/trading-audit.sql
```

```sql
SELECT run, symbol, to_timestamp(through_ms / 1000.0) AS last_sample,
       result->>'reason' AS decision, result->>'candidates' AS candidates,
       result->'training' AS training, result->'validation' AS validation
FROM research_trials ORDER BY through_ms DESC LIMIT 12;
```

## Data and baseline decisions

- [Unified WebSocket](https://docs.kraken.com/exchange/api-reference/unified-websocket) supplies [ten levels of depth](https://docs.kraken.com/exchange/api-reference/unified-ws/book), [taker trades](https://docs.kraken.com/exchange/api-reference/unified-ws/trade) and hourly funding references. Each book update applies all changes before truncation and [CRC32 validation](https://docs.kraken.com/exchange/guides/websockets/book-checksum-v2). Invalid books trigger reconnection. The two contracts currently use decimal power-of-ten ticks and lots. A size or tick change stops the process for review.
- The REST worker loads [instrument specifications](https://futures.kraken.com/derivatives/api/v3/instruments) hourly. New positions require active specifications younger than three hours, an online exchange, current funding and mark and book ages under four seconds. Missing data cancels new entries. A sustained market interruption requests an exit when depth is available again.
- The baseline targets a 45 bp move and requests exits at a 24 bp loss, a 12 bp reversal after a gain of at least 24 bp, opposing confirmation, or 180 seconds. The cooldown after closing is 45 seconds. Gaps and depth limits can increase actual losses.

## How baseline signals drive paper trades

The strategy `perpetual-flow-2` recomputes both markets on each public message and idle evaluation. Each contract has its own flow, prices, depth, recent outcomes and cooldown. Only the lead-lag calculation reads the other book. Signals use local receipt time, with exchange timestamps checked separately for freshness.

The base setup compares the current and four preceding UTC seconds of signed taker volume with a five-level book imbalance weighted by inverse level rank. It requires a spread of at most 3 bp, a trade in the last 1.8 seconds, at least two lots and the previous minute's average five-second volume, a flow imbalance of at least 50%, a depth imbalance of at least 10%, a 15-second impulse of at least 2 bp and directional efficiency of at least 0.45. Efficiency divides displacement by total absolute price travel using completed seconds and the latest mid. The signals must agree on direction.

Each market keeps 64 slots holding the latest book in each 100 ms interval. Historical lookups use samples at or before the requested time with at most 500 ms of additional age. Disconnections clear the windows. Trading requires 60 seconds of warmup, a current book no more than 500 ms old, an available two-sided test size and usable depletion and absorption histories. Missing peer and recovery data have zero weight and appear as null in JSON.

| Signal | Measurement and use |
|---|---|
| Liquidity depletion | Fraction of top-five ask volume lost minus the corresponding bid loss, divided by elapsed seconds over roughly one second. A positive value favors longs. Changes include cancellations and price levels shifting in and out of view. |
| Price impact | Buy minus sell VWAP cost beyond the best quote in bp. The test walks both sides at the same whole-lot size, limited by max trade value, contract maximum and 10% of displayed depth on each side. Divide by one tick in bp and clip to ±1. Positive means buying moves through more price levels in value terms. |
| Aggressive trade absorption | Signed flow imbalance times relative volume capped at one, discounted by favorable five-second movement up to the larger of 1 bp or two ticks. Absorbed buys weigh against longs and absorbed sells against shorts. A score of 0.80 or higher in the taker direction blocks entry. |
| BTC–ETH lead-lag | Compare the peer return from three seconds ago to one second ago with this contract's return from three seconds ago through now. Retain only the unmatched part in the peer direction. Ignore peer moves under 1 bp, mismatched starting times over 100 ms apart and peer books older than 500 ms. Divide the gap by 3 bp and clip to ±1. This assumes equal sensitivity. |
| Book recovery | A drop of at least 35% of a side's top-five volume in one update starts a timer until it regains 90% of its previous depth. A pending refill scores from 0 down to −1 over three seconds. Completed refills score from +1 immediately to −1 at the three-second timeout, fading to neutral over five seconds. Subtract ask from bid score and clip to ±1. |
| Net opportunity | Project the 15-second impulse in the flow direction over 30 seconds, scaled by absolute efficiency. Each of the five normalized signals adjusts that scenario by up to 5% in either direction. Cap the gross move by the minute range and 45 bp target. Subtract spread, both depth costs, two fees, slippage on both legs, two ticks for rounding and unfavorable funding over the maximum 180-second hold. |

The baseline net estimate must be positive and the last minute's range at least 1.25 times the cost estimate. The engine rechecks entry conditions throughout the simulated delay. The order size cannot exceed the tested size. Weights, horizons and cutoffs are hypotheses. The projection has no fitted probability or guaranteed return.

## Measuring projections

The dashboard and `/api/state` report current readings in `markets[].signal`. The account status in `markets[].gate` also includes open positions, cooldowns and risk stops. Journal entries record readings when orders queue, cancel on re-evaluation or open. The `Filtered` event samples rejected base setups while flat and outside cooldown, at most once per five seconds, repeating the same reason at most once a minute. The ledger CSV exports decision-time values.

Two independent checks use later order books, without placing orders or changing equity.

- A 30-second check follows the first base setup with a finite estimate in each group, positive or nonpositive, per contract. One check per group can be pending. Waiting for the configured entry delay, it prices both legs at the original test size and subtracts simulated fees and accrued funding. The exit uses the first eligible book at least 30 seconds after entry. Missing size, disconnections and timeouts count as incomplete. The `above_cost` and `below_cost` summaries report completed counts, profitable counts, incomplete counts, pending status and mean projected and observed returns. Both groups can include filtered setups. Concurrent checks can overlap, and missing data can bias means. These are hypothetical returns.
- A separate one-lot probe measures 60-second net returns of base setups. The first twelve observations form a simple mean, followed by an exponential moving average with weight 1/12. A nonpositive mean after at least twelve observations pauses that instrument's baseline entries while observations continue. Both checks avoid funding rollovers.

To review recorded checks by contract and projection sign, run this query in the Meridian database.

```sql
SELECT run, detail->>'symbol' AS contract,
       (detail->'signal'->>'net_bp')::float8 > 0 AS projected_positive,
       count(*) AS completed,
       avg((detail->'signal'->>'net_bp')::float8) AS projected_bp,
       avg((detail->>'return_bp')::float8) AS observed_bp
FROM journal WHERE detail->>'kind' = 'Forecast'
GROUP BY 1,2,3 ORDER BY 1 DESC,2,3;
```

## Execution and risk

All configurable defaults appear in [.env.example](.env.example). Fees are in basis points per side. The 5 bp taker assumption follows the [Kraken Pro futures schedule](https://www.kraken.com/pro/fees). The simulator applies an additional 1 bp of adverse slippage with adverse tick rounding. It waits for an exchange book timestamp at least 120 ms after the local signal, which conservatively includes transit time and clock skew. Orders can take up to 10% of displayed size per level and round down to whole lots. Exits can fill over several updates. There is no queue-priority or exchange matching simulation.

The account starts with $10,000 of USD collateral, a $1,000 position cap, 2× maximum entry leverage, a 0.2% sizing risk budget and a 3% peak-to-trough drawdown halt. These are simulation settings. Positive units are long and negative units are short. Opening deducts the fee and reserves margin. Closing credits signed price P&L minus the exit fee. Realized returns allocate entry fees proportionally. Exit equity estimates the remainder beyond visible liquidity at the last displayed price with modeled costs. It can overestimate a real exit.

Margin equity uses exchange marks plus unsettled funding. The engine applies the generic published margin band by marked position notional and reserves at least notional divided by the leverage cap. Maintenance breach halts the account and schedules a full unwind with an additional charge of half the base maintenance percentage. This simplified model omits region-specific tiers, partial exchange liquidation rules and insurance mechanisms. [Kraken contract details](https://support.kraken.com/articles/4844359082772-linear-multi-collateral-derivatives-contract-specifications) and [fee mechanics](https://support.kraken.com/articles/360048917612-fee-schedule) describe the underlying venue.

Funding accrues as negative signed units times the absolute USD hourly rate times elapsed hours. It settles hourly and on reductions. A missing rate interval flags incomplete accounting and halts entries. A late rollover update can fill the interval from the hour boundary.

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

Replace `--replay` with `--study` to run the offline research comparison on the first 7,200 usable frames per market. The study reports its result in `markets[].research` without modifying the baseline replay balance or publishing a live model. A shorter tape can produce only a preview. On the two recordings above the worker processed 650 and 475 research frames per asset and evaluated 180 configurations per asset per recording. Neither recording was long enough for a validation decision. The synthetic trend tests in `checks/model.c` exercise promotion and rejection separately.

The replay consumes receipt milliseconds followed by raw WebSocket JSON, including decimal precision. It uses fixed contract specifications, processes one message at a time and marks any open position at the end. It has no independent idle timer or REST refresh. Live results can differ during gaps. A longer forward test should compare net returns and drawdowns on new quiet and volatile periods, with the rules frozen and multiple delay and slippage scenarios.

## Runtime

The C loop stores both books and rolling windows in fixed memory. The timing histogram covers the local decision and risk computation only. It excludes transport, JSON decoding, checksum validation, scheduling and simulated order latency. An asynchronous queue holds 32 account snapshots and the event ring holds 128 entries. A failed write or an overflow stops the service. A hard crash can lose uncommitted updates.

PostgreSQL persists the latest run snapshot and new events in one transaction roughly once a second. Detailed observations are recorded every five seconds and on events, with seven days retained. The options worker, endpoint and dashboard were retired. Existing installations retain their historical volatility table untouched. New installations omit that table. Research frames are pruned hourly at six hours of age. Each worker batch holds up to 7,200 frames per contract in memory. Run summaries, research trial records and journal events are retained indefinitely. The five-minute equity curve is cached in the service.
