# QQQ entry analysis and deployed revision — 2026-12-22

QQQ's nine completed paper trades through **16:27:51.810 UTC** lost **$163.182** after modeled trading costs. Four trades won; average winner was $8.396 and average loser was $39.353. Profit factor was 0.171. The portfolio had already latched its 2% peak-to-current drawdown stop (observed maximum 2.0354%). All positions were closed. Increasing entry frequency would not address these observed losses.

The full QQQ event ledger was paired by entry sequence and reconciled to the dashboard's two agents. Per-trade price P&L less both fees reconciled to every exit. [Machine-readable findings and nine trades](qqq-entry-analysis-2026-12-22.json) retain the evidence and limitations.

## Findings

QQQ already has separate range-expansion, directional-efficiency and pullback-resumption features. It does not need an invented indicator name to explain this failure: its weighted score can admit a short impulse despite weak directional efficiency. The three largest losses had recorded directional-efficiency features of approximately +0.149, -0.040 and -0.140. These features were captured at **intent**, not necessarily at the eventual fill, under the old implementation. Some winning trades also had weak efficiency; this is not evidence that a particular cutoff guarantees better performance.

The fill path contained a concrete defect: it rejected a changed signal direction, but did not require the score to remain above the frozen entry threshold. Consequently an entry could fill after its qualifying score had weakened. Existing documentation described eligibility as revalidated more broadly than the code implemented.

The payoff imbalance remains a separate issue. Six exits requested net-gain protection; two of those ultimately lost money at the later quote. Two other trades hit protective stops, and the last closed on portfolio drawdown. Sampled quotes do not establish how alternative exit rules would have performed. Stops, targets, gain protection and fill delays were therefore not optimized against these nine outcomes.

## Changes deployed

`QQQ sustained entry v3.1` applies to both deterministic and AI QQQ entries:

- Require twenty observed samples spanning at least twenty seconds within the preceding minute. A gap over five seconds restarts this evidence window; the latest sampled feature must be no older than two seconds.
- Require a direction-adjusted efficiency feature of at least 0.20.
- Require a directional move already established at least five seconds earlier, exceeding the larger of underlying spread and observed noise, with a two-bp noise floor. Reject a current retracement greater than one noise unit.
- Repeat these checks and the **full frozen policy threshold** immediately before filling. A later AI threshold change cannot relax a queued order's frozen requirement.
- Record actual fill-time score/features in the entry event; preserve intent-time evidence in the intent event. Entry and intent reasons label this revision. AI context exposes the common entry rules.

These are fixed research defaults, chosen after examining this session, not fitted forecasts or independently validated alpha. They preserve qualifying calls and puts without requiring prior winning trades. No changes were made to SPY/crypto entry policies, position sizing, cost assumptions, existing position management or the drawdown latch. Checkpoint ABI/version remains 3; aggregate v3 statistics include the earlier entry rules and must not be presented as performance of this revision alone. Cohort analyses should join exits to the labeled entry event.

## Validation and deployment

- Native core tests passed, including both QQQ agents and directions, full-threshold cancellation, frozen AI threshold, noisy-path cancellation, intrasecond retracement, single-spike rejection, packet-burst warmup, stale samples, reconnect warmup and protective loss exits.
- The host sanitizer runner lacked `libasan.so.6`; the full Docker build passed its warnings-as-errors compilation, core/codec tests and address/undefined-behavior sanitizer tests in the build image.
- Isolated PostgreSQL verification passed v2 migration, v3 recovery, cash/open-position preservation, sampled capture, events, latched risk and changed-configuration rejection. Test schema: `nova_verify_8_1797957239252` in `flux_test`.
- The diagnostic examined 6,929 recorded QQQ samples. Of 524 observations meeting the old baseline score threshold, 130 passed the new setup rules. There were 386 efficiency rejections and eight sustained-move rejections. These are correlated observations, **not independent opportunities, simulated orders or an alternate P&L**. The diagnostic reconstructs path/noise from sampled quotes and uses recorded features; it excludes contract selection, allocation, AI policies, fill delay and portfolio risk. Much of this window occurred after the actual risk halt.
- The existing paper service was rebuilt and restarted. Post-restart cash, positions and agent counters reconciled across two new policy events. All three streams connected, persistence was healthy, cash/equity remained **$9,834.630330**, and the **drawdown halt remained true** with its original maximum drawdown. No post-change trades or improved returns are claimed.
- Pre-update checkpoint, execution ledger and equity backup: ignored `data/nova-before-qqq-v31-20261222.dump`. No account history was reset.

Build the reusable sampled-data diagnostic with `make -f nova/Makefile build/audit-nova-qqq`, then run `./build/audit-nova-qqq qqq-samples.jsonl` on ordered QQQ payloads exported from `nova_market_samples`.

The next profitability assessment requires unseen paper observations with explicit authorization to resume a halted account or a separately authorized paper experiment. Do not clear a portfolio risk latch merely to manufacture more entries. Even subsequent positive paper results would not establish executable returns from the selected free indicative feed; [Alpaca documents the indicative and OPRA stream choices](https://docs.alpaca.markets/us/docs/real-time-option-data).
