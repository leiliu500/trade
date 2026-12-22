# SPY and QQQ system analysis — 2026-12-22

As of **22:59:22 UTC**, SPY is losing in a very small sample; QQQ's revised entry cohort is positive and has recovered its earlier losses. Combined options realized net is **-$34.1574**. These are local paper results from one trading session, not evidence of executable profitability.

The full PostgreSQL ledger, sequences 1–2,218, reconciles to the frozen dashboard snapshot. Entry/exit prices, quantities, fees, gross/net results and each agent's counters reconcile. All 63 option closes were explicitly matched to their recorded entry sequence. Neither SPY nor QQQ has an open position. [Machine-readable results and individual trades](spy-qqq-system-analysis-2026-12-22.json).

| Asset / entry cohort | Closed | Wins | Win rate | Net after modeled trading costs | Profit factor |
|---|---:|---:|---:|---:|---:|
| SPY, all | 8 | 5 | 62.5% | -$34.58 | 0.45 |
| QQQ, all | 55 | 47 | 85.5% | +$0.42 | 1.00 |
| QQQ, earlier rules | 9 | 4 | 44.4% | -$163.18 | 0.17 |
| QQQ, sustained entry v3.1 | 46 | 43 | 93.5% | +$163.60 | 4.48 |

The QQQ cohort rows partition the QQQ total; do not add them to it. Spread and modeled slippage are included in fill prices. Fees are $2.40 for SPY and $11.00 for QQQ. AI and hosting expenses are excluded.

## SPY: reclaim signals dominate, and one stop overwhelms small wins

SPY combines observed IEX VWAP/quote-anchor acceptance, anchor reclaim and range rejection with baseline weights 0.50/0.30/0.20 and threshold 0.25. Every recorded entry intent had anchor reclaim as its largest weighted contribution. Absolute intent scores were only 0.253–0.315. The acceptance feature contributed little even though it has the largest nominal weight. This sample primarily tests the reclaim behavior, not a balanced combination of all three features.

Seven gain-protection exits produced **+$26.0050** in aggregate. A single put entry at **18:27:59 UTC**, `SPY261223P00727000`, lost **$60.5824** on its protective stop after 222.473 seconds. Its observed net MFE was zero; recorded net MAE reached approximately -12.46%. This trade explains why SPY lost despite winning five of eight trades.

Calls returned +$27.2350 across four trades; puts returned -$61.8124 across four. This is far too small a sample to justify disabling puts. Mean winning trade was $5.73 versus mean losing trade of $21.07. The median holding period was 19.7 seconds.

**Implementation gap:** [engine.c](../nova/src/engine.c#L227) repeats the full frozen threshold and setup check only for QQQ. SPY repeats freshness, session, spread and direction checks, but a same-direction signal that has fallen below its original threshold can still fill. SPY entry features and signal also remain the intent-time values; only QQQ refreshes them at fill. This is confirmed code behavior, not proof that any observed SPY loss was caused by a below-threshold fill. The existing ledger cannot establish that exact fill-time counterfactual.

Priority for a subsequent change: enforce SPY's frozen threshold again at fill and record fill-time signal/features separately from intent. This improves execution consistency and attribution; no profitability improvement is claimed without forward evidence.

## QQQ: revised entries are encouraging, but the win rate needs context

QQQ combines range expansion, directional efficiency and pullback resumption. The revised rule requires twenty observations over twenty seconds, direction-adjusted efficiency of at least 0.20, a move established five seconds earlier above noise/spread, and limited retracement. Both agents use these checks, repeated with the frozen score threshold at fill.

The revised cohort spans **16:53:29–20:41:41 UTC**. Its 46 closes earned $163.6020, averaging $3.56 each. Removing the largest winner leaves **+$110.9254**; the positive total is no longer mainly explained by the single $52.6766 target exit highlighted in the earlier eight-trade audit. However, the entry change coincided with a different time of day and portfolio-risk changes, so this is not a controlled before/after comparison.

Of the 46 revised closes, **44 used gain protection**, one hit its profit target, and one hit its protective stop. The stop lost $46.3004. Gain protection generated $157.2258 across the 44 exits, including two small losses when the later fill moved past the intended gain. Median hold was 74.4 seconds. The revised rule cancelled thirteen queued entries for weakened threshold, unsustained movement or noisy direction: six, four and three respectively.

The full QQQ sample illustrates the risk of judging by win rate: **85.5% winners still produced only $0.42 net**, because mean gains were $5.19 and mean losses $30.47. Keep revised-rule results separate from earlier losses while preserving both histories. Further entry/exit tuning should be evaluated prospectively across more sessions; this analysis does not support a new numeric threshold.

## Shared execution and reporting findings

| Agent | SPY closes / net | QQQ closes / net |
|---|---:|---:|
| Deterministic | 4 / -$39.04 | 28 / -$24.90 |
| AI policy | 4 / +$4.46 | 27 / +$25.32 |

Both revised QQQ lanes are positive: deterministic +$66.8388 and AI +$96.7632 over 23 closes each. Agents alternate allocation priority and trade at different times. These outcomes do not demonstrate that AI is superior. At the snapshot, both AI entry policies retain their asset's baseline weights and threshold; AI also selects bounded exit settings.

**Gain protection dominates actual holding periods.** The configured 120-second SPY and 180-second QQQ baseline minimum ages apply to reversal exits, not all exits. Gain protection can close earlier. There were no persistent-reversal or maximum-hold exits in this options sample. Increasing reversal minimum age alone would not directly change the gain-protection exits observed here. Actual later quote fills can turn intended protected gains into losses.

**Contract discovery narrows expiry choice before execution ranking.** [catalog.c](../nova/src/catalog.c#L53) keeps only four calls and four puts per root, ranked heavily toward nearer expiry. The later preference for roughly three days for SPY/four for QQQ operates only on those retained candidates. All 63 observed option trades used December 23 contracts, approximately 24–30.5 hours from their stored expiry at entry. Thus this session did not test a diversified three-/four-day expiry selection. If those horizons are intended, discovery needs to retain candidates at those horizons before ranking; that would be a strategy change requiring separate evaluation.

**Online QQQ cohorts are rolling, not durable totals.** They use the latest 1,024 portfolio events, including crypto activity. At this snapshot all 46 revised closes remain represented, but only two of the nine earlier closes remain in the online earlier-rule totals. Those two total -$65.6910 versus the full earlier cohort's -$163.1820. This is consistent with the documented scope, not an accounting discrepancy. As events age out, even revised results will shrink. Use full-ledger aggregates for day-to-day evaluation and consider durable per-rule statistics for longer-lived AI feedback.

**Market-data limits remain material.** Alpaca documents indicative option quotes as modified derivatives of OPRA and indicative trades as delayed; IEX equities represent a single exchange. These are suitable for evaluating this simulator's behavior but cannot establish obtainable live fills. See [Alpaca historical options data](https://docs.alpaca.markets/us/docs/historical-option-data) and [market data coverage](https://docs.alpaca.markets/us/docs/about-market-data-api). There are no supplied Greeks/IV in this implementation. No live order adapter or expiration settlement is implemented.

## Operational state and validation

The service and database reported healthy; storage was healthy, all three streams connected, and the account was unhalted. The options session was closed and option quotes stale after hours, with no open option positions. This snapshot therefore does not prove next-session feed readiness.

Portfolio equity was **$9,920.43**, including crypto results, versus $10,000 starting capital. The selected daily portfolio drawdown limit was 10%, with current risk-window drawdown approximately 0.167% and the next reset eligible at midnight UTC once flat and healthy. This is a shared portfolio control, not a separate SPY/QQQ daily loss budget. The ledger records a paper resume at 16:43:19 UTC and daily-risk configuration at 16:52:05 UTC; historical skip counts include the earlier halt and are evaluation counts, not missed trade counts.

`make nova-test` passed. The attempted native codec test could not compile because the host lacks `msgpack.h`; codec tests were not rerun successfully in this review. No production settings, strategy code, deployments or orders were changed. Only this report and its JSON audit were added.
