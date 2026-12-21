# Entry profitability audit — 21 December 2026

**Conclusion:** the system is operational, but its entry signals have not demonstrated an economic edge. Increasing activity, raising a signal threshold, extending holds, or changing AI weights is not supported as a profitable production change by this session. Production code, settings, database records and deployment were unchanged during this audit.

## Scope and account state

Cutoff: **21:45:22 UTC**. New-policy window begins **08:13:38 UTC**, approximately 13.5 hours earlier. The original account remains intact: equity **$9,909.71**, lifetime net **−$90.29**. Of that loss, **−$70.70** came from legacy-position trades and **−$19.59** from positions opened under the new policy metadata.

The audit matched all 4,253 completed trade records available at the cutoff with their entries, with zero unmatched exits, and reconciled champion P&L and closed counts to the engine snapshot. The production C parsing/indicator functions reconstructed 158,953 quote-feature rows from the recorded stream; all 304 new champion trades had matched decision-time features.

## New champion entries

| Asset | Closed trades | Winners | Net P&L | Average net return |
|---|---:|---:|---:|---:|
| BTC | 80 | 27 (33.8%) | $-3.95 | -9.89 bps |
| ETH | 97 | 20 (20.6%) | $-6.50 | -13.64 bps |
| SOL | 127 | 23 (18.1%) | $-9.14 | -14.22 bps |

All 304 entries were small exploratory trades; no entry qualified for calibrated full sizing. Total net was **−$19.59**, with **−$4.41 gross P&L after spread/slippage**, **$15.06 fees**, and **$0.12 funding**. Fees accounted for 76.9% of the net loss, but eliminating fees alone would still leave a loss. The average signed mid-price move was only **+0.56 bps**; average gross return after modeled spread/slippage was **−2.81 bps**, and average net return was **−12.89 bps**. Dollar losses are smaller with exploratory sizing; this does not establish an improvement in per-trade expectancy.

Configured round-trip trading fees are 10 bps, with another 2 bps slippage plus bid/ask crossing and funding. Kraken currently lists entry-tier futures maker/taker fees of 0.02%/0.05%, so the 5-bps-per-side taker assumption is consistent with the published base tier. The account-specific fee tier has not been retrieved. [Kraken fee schedule](https://www.kraken.com/pro/fees). Simply substituting maker fees while retaining taker-like fills would be an invalid simulation; queue position and adverse selection require explicit modeling.

## Why champion trading stopped

The last new champion entry was **16:58:50 UTC**, about **4 hours 47 minutes** before the audit cutoff. Cumulative exploratory **losses** reached **$25.197** against the **$25** budget; winning trades do not replenish that counter. It can exceed the threshold when already-open positions close. The sizing function returns zero for unqualified opportunities once this budget is exhausted (`src/research.c:226`).

The sampled current buckets remain negative, including BTC and ETH buckets with at least 30 labels and SOL buckets with 64. Thus the halt in entries is explained by exhausted exploratory risk capacity and lack of measured edge, rather than missing market data or broken AI memory. No automatic daily reset exists; blindly renewing this budget would resume the same negative-expectancy exploration. Shadow positions and passive labels continue collecting evidence without champion exposure.

AI memory is complete with zero memory errors. Four proposal rounds have staged 12 asset trials; nine asset trials were rejected, three remained active, and no policy was promoted. Working AI memory has not made the underlying signals profitable.

## Entry quality versus exit management

| Exit reason | Trades | Net P&L | Average net return |
|---|---:|---:|---:|
| profit_target | 44 | $4.73 | 22.12 bps |
| protective_stop | 70 | $-11.07 | -32.02 bps |
| signal_reversal | 84 | $-9.28 | -22.19 bps |
| time_exit | 106 | $-3.98 | -7.43 bps |

**170 of 234 losing trades (72.6%) never had a positive modeled liquidation P&L** at any recorded quote while open. Only 32 losing trades ever exceeded +5 net bps. This points primarily to insufficient entry edge, though exit design also deserves testing. Maximum favorable excursion uses hindsight and cannot be treated as a realizable profit-taking rule. Removing protective stops is not supported by these results.

## Chronological filter and horizon diagnostics

Ten fixed rules were evaluated on deterministic lane-1 shadow entries: no extra filter; signal strength ≥0.5, ≥0.7 or ≥0.85; aligned flow ≥0.2; aligned pressure ≥0.3; prior-five-minute range ≥2× or ≥3× estimated round-trip cost; strength/flow combined; and range/flow combined. Shadow lane 2 and AI trades were excluded from this diagnostic to avoid counting both threshold variants and AI mixtures as separate evidence.

The first 60% of elapsed time formed the earlier segment; the final 40% began at **16:20:40 UTC**. Nine trades spanning the boundary were excluded from segment comparisons. For each asset, the rule with the best earlier mean return among those with at least 30 earlier trades was then inspected in the later segment. These are post-hoc research diagnostics, not independent prospective validation.

| Asset | Best rule in earlier segment | Earlier n / mean net bps | Later n / mean net bps |
|---|---|---:|---:|
| ETH | five_min_range_ge_3x_cost | 96 / -11.98 | 24 / -14.24 |
| SOL | flow_aligned_ge_0.2 | 89 / -13.77 | 59 / -13.84 |
| BTC | five_min_range_ge_2x_cost | 151 / -10.33 | 60 / -11.70 |

**All 30 asset/rule combinations had negative average later-segment returns.** Higher scores are not a verified probability of profit: champion entries above 0.85 still averaged −12.06 bps. These selection diagnostics preserve historical exits and do not simulate replacement entries, altered allocation or a new portfolio; their dollar sums must not be presented as a deployable strategy backtest.

Fixed-horizon markouts were also checked at 1, 5, 15 and 30 minutes using non-overlapping decision grids within each asset/agent/horizon, delayed executable bid/ask prices, the configured fee/slippage assumptions, and a funding debit. Labels spanning the split or a quote gap longer than five seconds were excluded. None of the 36 asset/agent/horizon combinations had positive means in both segments. An apparent BTC reversion opportunity at 30 minutes illustrates overfitting risk: +17.15 bps over 12 earlier samples became −9.38 bps over nine later samples. These are horizon labels, not stop/target simulations.

## Prioritized work to seek better entries

1. **Expand the signal information rather than just the threshold range.** The current flow update is `flow = .85 * flow + .15 * side`; quantity is validated but not used (`src/engine.c:437`). A tiny trade and a large trade contribute equally. The pressure feature is a single top-of-book quantity imbalance. Implement and evaluate separate causal signed-volume and persistent-liquidity features; retain the existing count-flow feature as a control rather than assuming the new feature must outperform it. A full L2 book would support depth/replenishment features, but does not itself guarantee edge.

2. **Test distinct asset hypotheses in shadow execution.** For BTC, evaluate volume-backed pressure continuation and compare it with the existing impulse policy; BTC impulse was least negative in the champion sample (−6.84 bps over 25 trades), not profitable. For ETH, test a lagged, learned BTC beta and residual persistence/reversion against the fixed 0.7 coefficient. For SOL, prioritize liquidity-shock/exhaustion hypotheses over increasing impulse exposure: current SOL impulse averaged −17.18 bps over 45 champion trades. These are proposed experiments, not validated improvements.

3. **Train and select against the executed policy payoff.** Existing calibration labels use maximum-hold markouts, but the actual system often exits via stops, targets and signal reversals. Build candidate-specific net-return labels from the same delayed fills and exit rules used by the broker, and retain an unseen time block for assessment. Evaluate return in bps, turnover, fill rate, drawdown, sample count and activity together. Estimate returns with a modest cost margin; do not require every trade to win.

4. **Broaden bounded research beyond weights and ±0.08 thresholds.** Current deterministic trials mostly tune entry thresholds; AI mixtures reuse the same three base signals. Add versioned, bounded feature/horizon/exit-policy candidates with a fixed comparator, one common allocator and rollback. Preserve validation blocks and a candidate registry so repeated searches cannot silently reuse the same holdout until a lucky winner appears. Use independent days/regimes before increasing size.

5. **Make research activity and capital activity explicit.** Keep shadow discovery active when champion exploration pauses, and surface the exhausted budget plus latest champion/shadow entry times on the dashboard. Any future replenishment should be a deliberate, bounded research-budget policy tied to new evidence, not an unlimited reset that hides losses. All new candidates should first be tested with the existing loss constraints.

6. **Evaluate execution improvements with realistic fills.** Current mean simulated fill delay is approximately 1,012 ms, despite microsecond local computation. Faster executable quotes or a validated maker model may improve costs, but changing a latency number or fee constant alone cannot establish profitability. AI/hosting expenses also remain outside reported trading P&L.

## Artifacts and reproduction

- `docs/entry-profitability-2026-12-21.json`: full aggregate, filter, excursion and horizon diagnostics.
- `tools/audit_entry_features.c`: offline feature reconstruction using the production C core.
- `tools/analyze_profitability.py`: read-only ledger matching, reconciliation and chronological diagnostics.
- Raw input exports are local temporary files under `/tmp/flux-profit-*`; source records remain in PostgreSQL. Raw market data and credentials were not added to the repository.

Compile the helper against the same core files and libraries as the unit tests, replacing `tests/test.c` with `tools/audit_entry_features.c`. It takes a captured-packet JSONL and cutoff timestamp, and writes feature CSV. Run the Python audit with state JSON, event JSONL, feature CSV and output JSON arguments. Input events are objects with `id`, `at_ms` and `payload`; packets contain `recv_ms` and `payload`. The helper performs no database writes or API calls.

Validation performed: helper compiled with `-Wall -Wextra -Wpedantic -Werror`; reconstructed quote count exactly matched the engine snapshot; all new champion entries matched features; trade counts and champion net P&L reconciled to the engine; chronological boundary trades were purged. This is one session with correlated agent trades and post-hoc diagnostics, so it does not establish out-of-sample profitability.
