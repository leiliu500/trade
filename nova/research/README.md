# NOVA instrument research · December 28, 2026

The five first-ranked proposals run as a forward paper experiment. The new executable is C17. It has no order endpoint, AI calls, PostgreSQL credentials, share holdings, spot legs or staking inputs. The existing NOVA engine serves the dashboard and continues making its own decisions. The model constants below are experimental judgments. No performance threshold has been validated.

## Run and inspect

From the repository root with the standard NOVA environment configured, run

```sh
docker-compose up -d --build system research
docker-compose ps
curl -fsS http://localhost:3001/api/research
```

Open [Research](http://localhost:3001/#research) and select an asset for the entry or exit decision, data gaps, marked exposure, closed results, indicators and last ten closes. The worker polls about every 30 seconds even when the browser is closed. The tab refreshes every 15 seconds while visible. A report older than 150 seconds is marked stale. The C server has a read-only mount of the report volume. The database is private to the worker.

For a native build use the dependencies in [NOVA setup](../README.md), including SQLite 3 development files. The commands below run the C checks and a single cycle against an existing engine. Native invocations use the current working directory for their private state and report. Run a persistent worker from the C server's working directory and omit `--once` for continuous observation. Use environment variables for Alpaca credentials.

```sh
make -f nova/Makefile build/nova-research research-test research-sanitize
NOVA_URL=http://127.0.0.1:3001 ./build/nova-research --once
./build/nova-research --health
make -f nova/Makefile research-proof LEAN=lean
node nova/tests/research.cjs
```

The last two checks use Lean 4.24 with Std, and Playwright with Chromium, respectively. Neither is a worker dependency. The browser check uses mock data by default. Set `NOVA_URL` to check the running dashboard and optionally `CHROMIUM_PATH` to select a local executable.

## Measurement

The first fresh reconciled `nova_perp_v2` snapshot fixes the start time, capital, cost parameters and both incumbent agents' cumulative closed results by asset. Each cycle waits for a second engine snapshot covering the sampled observations. Subtracting the stored counters gives all incumbent closes over the same interval, including trades opened before the start. This works across restarts and event-ring rollover. Regressing counts, a changed cost configuration, a wrong ledger, incomplete history or unavailable storage prevent publication of an inconsistent comparison.

Net equals execution price P&L plus signed funding less both fees plus any explicit isolated-margin adjustment. NOVA reports funding paid as a positive charge. The benchmark reverses this sign and derives closed fees from gross, net and funding so a still-open entry cannot affect them. A strict positive net counts as a win. An entire ladder or partially reduced position counts once when fully closed. Open marks and pending intents stay separate. No difference is displayed until each side has a close. Lifetime is context only.

Each research asset starts with an independent copy of the initial capital. NOVA shares one account across markets. Do not sum the five books as a single account. Net dollars, win rates and trade counts describe the same clock window with different exposures, funding models and execution cadences. There is no control for equal risk, capital utilization or individual entry opportunities. Trading costs exclude AI and hosting. The research drawdown is peak to sampled marked equity, including simulated exit costs, with a latched 10% halt per book.

The SQLite volume `research-data` stores the versioned, same-ABI checkpoint, including pending trades, open positions, funding timestamps, open interest and baseline counters, and an append-only table of completed trades keyed by asset and close time. A single writer lock and one transaction cover each update. A successful commit precedes atomic publication of `research-status/report.json`. The old experimental ledgers are never imported. Do not reuse a ledger after changing the policy, representation or cost model. Archive the prior volume and use a new experiment identity.

Missing or stale observations cannot generate an entry. Any detected gap longer than three minutes while open, apart from the overnight options session boundary, flags the comparison on the next observation and suppresses the difference. A missing option leg leaves the basket visibly unpriced. Sampling can miss intraperiod stops and liquidations. Exit requests use a later observation, except for an observed liquidation. No interpolation, synthetic fills or forced end-of-sample closes are used.

## SPY-1 and QQQ-1

The [Alpaca chain endpoint](https://docs.alpaca.markets/us/reference/optionchain) supplies indicative bid, ask, sizes, IV and Greeks. [Indicative quotes are modified](https://docs.alpaca.markets/us/docs/historical-option-data). The model assumes theta per day and scales quoted vega by 100 to express per 1.00 IV. One contract represents 100 units. It uses the nearest absolute 50-delta contract within 0.08 as an ATM proxy and contracts within 0.03 of the target delta. No stock feature enters the selection. It considers expiries 7–21 calendar days out in ascending order and reads 1–28 days for neighbors. Quotes must be two-sided and at most 90 seconds old.

| Decision | SPY | QQQ |
|---|---:|---:|
| Structure | 1 put spread | 3 iron condors at different expiries |
| Put delta magnitude / wing width | 0.18 / $1 | 0.16 / $2 |
| Minimum theta / absolute vega at entry and in life | .002 / .001 | .0025 / .0015 |
| Minimum put IV / ATM IV | 1.01 | 1.015 |
| Minimum credit / max wing width | .055 | .075 |
| Maximum ATM IV inversion | .025 | .018 |
| Caps on absolute delta, gamma, vega and max loss divided by equity | .006, .0005, .65, .065 | .004, .0004, .50, .055 |
| Profit capture / adverse multiple of credit | .50 / 1.50 | .45 / 1.25 |
| Short delta touch / exit DTE | .38 / 3 | .32 / 4 |

QQQ measures put IV minus call IV at the initial deltas and moves the call target from .135 further out by any excess call skew, floored at .05. For event premium, interpolate total variance at adjacent available ATM tenors, assumed non-event. The square root of positive excess variance is the model event move. At 1.5% or more, exclude or request exit. This assumption cannot identify every earnings event. A missing bracket also blocks entry and requests an exit if open.

For nonzero gamma, a first position in only one or two expiries puts 100% of absolute gamma in the nearest two. Enter three tenors together to respect an 85% cap. Bound the scenario loss to 4% of equity at +.08 IV and a 4% move using the first ATM strike as a pricing reference. Scenario loss omits delta and time, per OQ-3. Greek exposure is summed across legs and buckets. Size in whole copies under the four caps, fees, depth and shock reserve. Open at most one basket per asset per session, from 15 minutes after open until 30 minutes before close. Require the same legs and new quotes on confirmation. An exit on any component closes the basket together.

The expiry payoff bound is max wing width less credit for each structure before costs. A buyback at crossed bid/ask plus slippage can cost more. Early assignment, dividends, exercise and expiration settlement are outside the simulation. The program does not create stock positions when a quote disappears. Losses can cluster across expiries.

## BTC-P1, ETH-P1 and SOL-P1

The mark, index, open interest, quotes and 168 hourly funding rates come from Kraken linear perpetuals only. Use the [published absolute funding rate](https://support.kraken.com/articles/4844359082772-linear-multi-collateral-derivatives-contract-specifications) in USD per coin per hour and prorate partial periods. Require the current absolute and relative rates to agree with the ticker. Use the last 24 completed hourly mark log returns for realized volatility. Positive rates select shorts and negative rates select longs. Receiving-side funding does not hedge the price risk.

| Experimental constant | BTC | ETH | SOL |
|---|---:|---:|---:|
| Holding limit in hours | 24 | 18 | 6 |
| Leverage / maintenance assumption | 2 / 1% | 1.5 / 1.5% | 2 / 2.5% |
| Adverse trigger / quantity increment | 4% / .0001 | 5% / .001 | 6% / .01 |
| Max flip drag / margin | 30% | 20% | 10% |
| Annualized funding floor | 50% | 80% | Rank gate |
| Minimum coverage / liquidation distance in volatility units | 1.25 / 3 | 1.50 / 4.5 | Headroom rule |

The planned loss budget is 0.09% of current book equity, rounded down by quantity increment. It includes the trigger distance from the simulated fill, taker fees and funding at the worse of the observed adverse rate and .005 per hour, under a 110% notional scenario. Exceeding the mark ceiling requests an exit. BTC and ETH cap notionals at 100% and 75% of NOVA's crypto size. Recompute the simplified isolated boundary from fill price, maintenance assumption and remaining margin after fees and funding. Liquidation writes off remaining posted margin. Exchange-specific tiers, partial liquidation mechanics, ADL and insolvency are outside this model.

BTC and ETH require an hour of observed open interest. Veto crowding at 5% and 4% growth respectively when extreme absolute funding is nondecreasing over three records. Exit on two paying intervals, a volatility-distance breach, a price stop, or basis loss exceeding 100% or 75% of collected funding respectively. Basis loss uses the exact index times change in relative basis component of mark P&L. Nonpositive funding after entry activates the basis stop.

ETH also needs the favorable 90th percentile, with 20% of the horizon charged at the worst recorded adverse rate. A contrary basis of at least .002 and hourly funding magnitude of at least .0001 for two observations blocks or exits. ETH requires a trusted fresh liquidation-level and upgrade snapshot. Public ticker data alone is insufficient. Use `research-data/eth-risk.json` or `ETH_RISK_FILE` with integer UTC milliseconds in `at`, boolean `upgrade` covering the relevant upgrade exclusion window, and a `shelves` array of objects containing positive `price` and `usd`. Update atomically at least every five minutes. Missing or stale data blocks entry and requests exit. Count levels in half-open price intervals. At 2% of OI reduce once by half. At 5% exclude or exit. A stale, incomplete or unverified feed cannot be assumed empty.

SOL requires a favorable rank of .975 or two hours at the cap, operational Solana and Kraken SOL status signals and liquidation headroom of at least 2. **A gap can skip the stop and consume all posted margin.** The ten-loss geometric budget assumes each loss equals plan. Reduce once at 75% of the planned price move. Request full exit at the stop, degraded or missing status, impaired headroom, two non-extreme funding hours or time limit.

## Replay and evidence

```sh
./build/nova-research --replay SPY snapshots.jsonl
./build/nova-research --replay BTC records.jsonl
```

Each line is one strictly increasing observation with `asset` and `at` in integer UTC milliseconds or ISO 8601. For SPY/QQQ include `entry_ok` from the session clock and the Alpaca `snapshots` map. For perps include `mark`, `index`, `bid`, `ask`, `bidSize`, `askSize`, `openInterest`, positive 24-hour `sigma` and a Kraken `rates` array ending at the current UTC hour, with `timestamp`, `relativeFundingRate` and `fundingRate`. Include `network_ok` for SOL or `risk` for ETH. Replay uses $10,000, a $100 BTC size cap, 5 bps taker fees per side, $0.10 per option contract per side and 2 bps adverse slippage. Output goes only to stdout. Inputs must be point-in-time and aligned to the instrument. A sequence of underlying candles cannot reconstruct historical option chains or liquidation data.

[Rules.lean](Rules.lean) checks mathematical statements over integer ticks and rational inputs. These include spread and condor expiry limits, Greek bucket partitioning, ratio thresholds, the conditional event variance identity, funding drag, streak counting, margin changes, basis attribution, shelf additivity and geometric loss sizing. The continuous path claim requires a continuity hypothesis. These proofs do not verify the compiled floating-point C implementation, data quality, successful exits or profitability. [C tests](../tests/native_research.c) check synthetic decisions, costs, gap outcomes, input validation, matching and restart behavior.

This is a forward observation window. The historical crisis windows in the proposals have not been backtested. Preserve separate development and out-of-sample intervals when archived chains, mark paths and risk records become available. Report missing coverage and adverse periods alongside returns.
