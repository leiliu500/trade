System analysis — 21 December 2026

The deployment is operational, but its current strategies have negative observed expectancy and two confirmed correctness defects. It is a paper trading research system, not a validated profitable execution platform. The most useful next work is restoring trustworthy feedback and measuring economic edge; further CPU optimization is not the immediate constraint.

Runtime figures below use the 07:46:54 UTC snapshot, approximately 58 minutes after the original paper-account start. This includes preview activity and service restarts. The database query was taken shortly afterward; completed-trade figures were filtered to the runtime cutoff. The sample is short and trades are correlated, so these results do not establish long-term performance.

| Metric | Observation |
|---|---:|
| Initial paper capital | $10,000.00 |
| Marked equity, including estimated liquidation costs | $9,942.17 |
| Total net P&L | −$57.83 / −0.578% |
| Maximum observed drawdown | $57.87 |
| Champion entries / closed trades / open positions | 115 / 103 / 12 |
| Closed-trade winners | 6 / 103 (5.83%) |
| Closed-trade gross P&L, after modeled spread/slippage but before fees/funding | −$18.81 |
| Closed-trade execution fees | $35.08 |
| Closed-trade estimated funding | $0.32 |
| Closed-trade net P&L | −$54.21 |
| Engine mean decision time | 6.04 µs |
| P99 decision histogram upper bound | 16.384 µs |
| Audit / capture drops | 0 / 0 |
| Promotions / rollbacks | 0 / 0 |

The process and PostgreSQL containers were healthy. Sampled resource usage was 0.38% CPU and 11.95 MiB for the C process, and 4.76% CPU and 48.54 MiB for PostgreSQL. These are point samples, not capacity or load tests. PostgreSQL held about 21.8 MB including 18,791 captured packets at the later SQL measurement.

| Agent | Entries | Closed | Net winners | Closed-trade net | Marked net including open positions |
|---|---:|---:|---:|---:|---:|
| Impulse rider | 39 | 36 | 2 | −$26.93 | −$28.35 |
| Liquidity absorption | 29 | 26 | 1 | −$11.16 | −$11.68 |
| Elastic reversion | 27 | 24 | 2 | −$9.62 | −$10.34 |
| AI policy pilot | 20 | 17 | 1 | −$6.50 | −$7.46 |

| Asset | Closed trades | Net winners | Closed-trade net |
|---|---:|---:|---:|
| BTC | 26 | 5 | −$10.89 |
| ETH | 31 | 1 | −$14.94 |
| SOL | 46 | 0 | −$28.38 |

The losses are not explained only by the initial preview. The cohort opened after the final deployment at 06:57:28 UTC had 70 closed trades, 6 winners, and −$39.70 net at the cutoff. All eight shadow variants also had negative marked P&L in the snapshot.

1. **High priority — the AI's completed-trade memory is broken.**

   `src/state.c:67` serializes the lane with a double-valued helper, producing `0.0`. Both performance queries in `src/ai.c:68` and `src/ai.c:70` cast that JSON text directly to PostgreSQL `int`. PostgreSQL rejects `0.0` as integer text. The loop at `src/ai.c:77` silently ignores failed results and supplies empty arrays.

   This is confirmed both by a read-only reproduction and by service-originated PostgreSQL errors every ten minutes from 06:58 through 07:48 UTC. AI summaries explicitly report that completed-trade and asset-level memory are absent even though the ledger contains those trades. Previous reviews and aggregate engine statistics still reach the AI; it is not completely blind. The displayed AI error count remains zero because it tracks API/output success rather than memory-query health.

   Repair requires integer serialization for discrete fields, compatibility with existing numeric JSON rows, explicit query-error reporting, and a real PostgreSQL integration test that checks nonempty known outcomes. API response validation alone is insufficient.

2. **High priority — malformed market data can crash the C process.**

   `src/feed.c:37` calls `json_object_get_string` on a present-but-null timestamp and passes its NULL result to `strptime` at line 39. An isolated test containing an otherwise normal ticker with `"timestamp": null` exited with SIGSEGV (signal 11). The production service was not used for this probe. No such crash was observed in the current live feed; this is a confirmed input-handling defect.

   Reject null and unexpected timestamp types before parsing; add malformed-field, array-element, and boundary tests. The existing 56 checks still pass, demonstrating that their coverage did not include this failure.

3. **High priority — signal strength is not calibrated to expected profit after costs.**

   `src/engine.c:300` adds an arbitrary scaled fee/spread penalty to a dimensionless signal threshold. It does not estimate expected return in basis points over the intended holding period. With current configuration, a round trip starts near 12 bps plus the observed spread and funding: 5 bps fees and 1 bp slippage per side. Passing a score threshold does not demonstrate the ability to recover those costs.

   At the cutoff, gross closed-trade P&L was already negative; fees then accounted for approximately 65% of the closed net loss. Of 103 exits, 51 were time exits and 45 were signal reversals. Only two reached a profit target. Time exits lost $21.68 and signal reversals lost $29.25. Removing stops or merely forcing more entries would not establish an edge.

   Measure forward returns and adverse/favorable excursion by asset, signal and horizon; calibrate an expected net-return estimate using chronological training/validation splits. Keep controlled exploration in shadow trading instead of raising thresholds blindly until activity disappears. Preserve current costs and the loss history when comparing changes.

4. **High priority for the latency objective — price-update cadence, not local C speed, is the present bottleneck.**

   The active adapter subscribes to `ticker` and `trade` only (`src/stream.c:41`). It does not maintain an L2 order book. Order decisions and position management run on ticker messages; trade messages only update the flow feature (`src/engine.c:393`). Recorded ticker intervals had medians of 1,000–1,001 ms per asset. Mean exchange-timestamp-to-receipt age was approximately 80–86 ms; that measurement includes clock offset and is not a pure network-latency measurement.

   The simulated order-intent-to-fill median was 1,000.5 ms and P99 was 2,003.85 ms. The configured 75 ms is a minimum eligibility delay followed by waiting for a later quote, not an observed execution latency. The roughly 6 µs engine time is useful but does not make this a microsecond execution system.

   If subsecond trading is actually needed, add and validate a faster executable-price feed/L2 book, instrument parsing-to-decision and intent-to-ack-to-fill separately, and model venue execution. Do not present local CPU measurements as exchange latency.

5. **Medium priority — policy adaptation is narrower than the requested recursive intelligence.**

   Current deterministic experiments adjust a shared per-agent entry threshold by ±0.08 (`src/engine.c:484`). BTC, ETH and SOL have different formulas and holding policies, but experiment performance and the promoted threshold are pooled across the three assets. AI adaptation is restricted to mixtures of the same three specialists; it does not discover new features, exit rules or a new execution policy.

   Validated AI weights are copied directly into the active paper agent at `src/state.c:190`; validation checks schema/numeric bounds, not profitability. There is no separate shadow acceptance gate for an AI weight revision. The threshold experiments also use lifetime maximum drawdown (`src/engine.c:459`) while resetting only evaluation counters (`src/engine.c:479`). A bad historical period can therefore disqualify a later candidate even after its evaluation window resets. Trial identities and policy versions are not recorded on each trade.

   Zero promotions at the snapshot is not itself a malfunction: the initial one-hour gate had not yet elapsed, and the observed candidates were losing. Priorities are per-asset trial accounting, explicit policy versions, window-specific risk statistics, shadow evaluation of AI revisions, and prospective evaluation that controls correlated trades and repeated selection.

6. **Medium priority — agent portfolios need an execution allocator.**

   Each specialist independently opens a position per asset. The snapshot included simultaneous SOL longs and shorts in different agents. This is valid as separate counterfactual research books, but an executable account needs a common allocation/netting layer with explicit attribution. Otherwise opposing suggestions can create fee-paying turnover without a corresponding portfolio-level benefit. A single shared broker should turn specialist signals into net target exposure while retaining virtual attribution for research.

7. **Operational work remains before funded trading.**

   `src/main.c:47` rejects live mode. Private Kraken execution, exchange fills/positions reconciliation, instrument increments, venue-side protection, and explicit funded risk limits are absent. Funding on the active Unified feed uses a conservative fallback rather than actual settlement reconciliation. Storage checkpoints have a short uncommitted window and native-ABI recovery limitations. Capture retention is unbounded. Dashboard health checks accept freshness in any one market and do not detect the AI memory defect. No automated database/AI-memory integration test was present to catch that defect.

The in-memory ownership model, bounded queues, asynchronous persistence, separate AI worker, explicit paper labeling, cost accounting, and retained loss history are useful foundations. They do not establish strategy profitability.

Recommended order: repair AI memory and parser validation; add integration tests and truthful health indicators; measure cost-adjusted edge separately for BTC/ETH/SOL; introduce portfolio allocation and per-asset/versioned experiments; only then invest in a funded execution adapter and further latency optimization.

This analysis did not modify strategy code, configuration, database records, or the running deployment. It used telemetry, read-only SQL, source inspection, the existing test suite, and a separate temporary parser probe. Analysis artifacts are stored alongside this report.
