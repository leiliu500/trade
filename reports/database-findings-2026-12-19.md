# Why recorded price movement did not generate trades

Analyzed **12,522 stored samples per market**, December 19, 2026 **02:40:56.958–06:09:59.644 UTC**, across six Kraken paper sessions. The reproducible cutoff is `1797660600000` epoch milliseconds. Results are in [database-audit-2026-12-19.json](database-audit-2026-12-19.json).

The user selected the basic spot tier. The [Kraken fee schedule](https://www.kraken.com/pro/fees) reviewed during this analysis lists **0.80% taker / 0.40% maker** at the entry tier. This system simulates market orders crossing the spread, so the existing **80 bps taker fee per side** is appropriate. Applying maker fees to these fills would misstate costs. Slippage stays at 2 bps per side.

## The primary constraint is cost relative to movement

| Quote-only hindsight bound | BTC/USD | ETH/USD |
|---|---:|---:|
| Largest recorded ask-to-later-bid rise within 120 seconds | 50.43 bps | 122.48 bps |
| Best corresponding net return after fees/slippage | **−113.05 bps** | **−42.18 bps** |
| Positive recorded starts within 120 seconds | **0** | **0** |
| Best net return within 30 minutes | −96.11 bps | −13.77 bps |
| Best net return within 60 minutes | −80.47 bps | +20.44 bps |

These deliberately optimistic bounds give a hypothetical entry the best recorded future bid within the horizon. They ignore stop losses, depth limits, execution competition, and intraperiod data gaps. They are **not achievable trading results or a predictive strategy**. Entries/exits use recorded fresh quotes at least one second apart. Unrecorded subsecond opportunities cannot be ruled out from one-second snapshots.

ETH's best one-hour-window example buys at an ask of $1,547.27 at 05:12:31.884 and sells at a bid of $1,576.07 at 05:45:28.419: a **32.94-minute** hold. Its hindsight net return is only 20.44 bps after the modeled costs, and its timing was not knowable in advance. The existing maximum hold is **120 seconds**. Extending that limit does not establish a profitable signal and was not done automatically.

“Edge below costs” was the first recorded blocking gate in 11,504 BTC snapshots and 11,766 ETH snapshots. Other gates could simultaneously fail; the original status reports only the first reason. Historical price change by itself is not a cost-clearing entry forecast.

## Response speed and separate asset behavior

A read-only runtime check of session 6 observed **7.01 µs average decision computation**, **685 µs maximum**, and **100.17 ms average elapsed decision interval** over 110,981 decisions. The requested interval is 100 ms. This is not evidence of a CPU backlog. It does not measure exchange execution latency or prove that no subsecond move was missed.

| Recorded metric | BTC/USD | ETH/USD |
|---|---:|---:|
| Median spread | 0.021 bps | 0.064 bps |
| 95th-percentile spread | 0.021 bps | 2.058 bps |
| Median age of last received trade | 1.65 s | 3.91 s |
| Samples where last trade was older than 3 seconds | 29.6% | 58.3% |
| 95th-percentile absolute 120-second midpoint change, within-session | 17.14 bps | 24.84 bps |

Trade ages are derived from persisted v2 metrics, not a complete tick-by-tick interarrival distribution. Price-change distributions exclude session-crossing endpoints and use the first recorded endpoint after the target horizon, with at most 1.5 seconds of overshoot. They describe the observed sample and are not return forecasts.

BTC and ETH already maintain separate indicator/position state. The research extension now computes **separate volatility-scaled candidate thresholds from each market's own quotes**, using a common auditable framework. It does not impose arbitrary “BTC versus ETH” formulas or silently loosen ETH's production stale-flow gate.

## New causal research indicators

Implemented in `src/opportunity.c`, with 128 preallocated timestamped midpoint samples per market, sampled about once per second. A data interruption over five seconds clears the rolling window. Require 120 seconds of history, and retain no more than one candidate every 30 seconds per market.

1. **Volatility-adjusted continuation:** measure 30-second midpoint return and realized variation `V30 = sqrt(sum(one-second log_return_bps²))`. Require return at least `max(5, 2*V30)` bps, positive five-second movement, directional efficiency at least 0.35, and a break above the previous 60-second high by `max(0.5, spread_bps, .5*V30/sqrt(30))` bps.
2. **Pullback recovery:** require a trailing 120-second range of at least `max(10, 2*V30)` bps, current midpoint 20–65% of the way from that window's low to high, a still-nonpositive 30-second return, and a positive five-second rebound of at least `max(2, V30*sqrt(5/30))` bps.
3. **Range-to-cost coverage:** compare the past 120-second high/low range with the exact price-movement hurdle `10,000 * [ask*(1+slippage)*(1+fee)/(bid*(1-slippage)*(1-fee)) - 1]`. This is an observed-range diagnostic, **not an expected-profit estimate**. A past range above cost would still not validate an entry.

Directional efficiency is net midpoint displacement divided by the sum of absolute midpoint changes over the same window. All calculations use only data available at the observation. Each asset computes its own realized variation and thresholds. The formulas and constants were fixed before evaluating candidate outcomes, after inspecting aggregate ranges; they are research hypotheses, not discovered alpha.

## Candidate outcomes

| Market | Breakout candidates | Recovery candidates | Mature 120-second outcomes | Positive net outcomes |
|---|---:|---:|---:|---:|
| BTC/USD | 22 | 14 | 34 | 0 |
| ETH/USD | 15 | 40 | 52 | 0 |

All **91** candidate observations had a trailing range smaller than the current cost hurdle. Among the **86** candidates with measurable delayed-entry/two-minute-exit outcomes, **all were negative** after costs. Later-period mean 120-second net returns were approximately −160 bps for BTC breakouts, −162 bps for BTC recoveries, −161 bps for ETH breakouts, and −161 bps for ETH recoveries.

**38 of those 86 outcomes had positive raw ask-to-bid price movement before fees/slippage.** This directly separates detecting a rising price from achieving a profitable trade: some candidates caught upward movement, but none covered the selected execution costs. Raw movement is reported alongside net results without changing the fee assumption.

These are hypothetical quote returns, **not executed paper fills or portfolio P&L**. Entry uses the next fresh quote at least one second after detection and with a quote timestamp newer than detection; unavailable entries after five seconds are censored. Exit uses the first fresh quote at or after 30/120 seconds from entry, with up to five seconds of overshoot. Samples crossing a session boundary or the 70% chronological comparison split are censored. Outcomes can overlap and are correlated; stops, liquidity participation and order queues are not simulated here. The comparison is diagnostic, not a pristine blind validation set.

The candidate rules therefore remain **research-only**. The dashboard displays candidates, volatility-adjusted thresholds and cost shortfalls, and the event ledger records `research_candidate` observations. **They do not queue orders or relax production cost/risk checks.** The evidence supports measuring more conditions, not manufacturing trade activity that would lose money under the selected fees.

## Reproduce

```sh
sh scripts/export_market_samples.sh 1797660600000 /tmp/pulse-db-audit-samples.ndjson
docker build --target builder -t kraken-pulse-build .
docker run --rm -v /tmp/pulse-db-audit-samples.ndjson:/data/samples.ndjson:ro kraken-pulse-build ./build/opportunity_scan /data/samples.ndjson > /tmp/pulse-db-candidates.ndjson
python3 scripts/audit_database.py /tmp/pulse-db-audit-samples.ndjson /tmp/pulse-db-candidates.ndjson --output /tmp/database-audit.json
python3 tests/test_database_audit.py
```

The C scanner shares the research indicator implementation with the live engine. Database snapshots are coarser than the live decision loop, so offline detections approximate what those rules would have observed from the stored quotes; they are not an exact reconstruction of live 100 ms decisions. No fee, holding limit, or execution rule was optimized on these outcomes.
