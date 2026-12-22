# SPY/QQQ execution and reporting fixes — 2026-12-22

SPY queued entries now repeat the full frozen signal threshold at fill, and entry records contain the signal and features actually used for execution. Option discovery retains choices near the intended expiry horizons. QQQ entry-rule totals now cover the full execution ledger instead of shrinking as the recent-event ring rolls over.

## Changes

- **SPY fills:** Both agents and both call/put directions reject a weakened, zero or reversed score before purchasing premium. A later AI proposal cannot lower an existing intent's frozen threshold. Intent metadata remains intact; filled-entry metadata is refreshed. QQQ retains its existing sustained-path checks. Crypto entry rules and all existing position-management rules are unchanged.
- **Discovery:** Each root retains up to four calls and four puts. Two slots per side preserve near-expiry choices; the remaining slots prefer distinct candidates near three days for SPY or four days for QQQ. The candidate lists are de-duplicated, with fallback for sparse/overlapping pools. Final execution ranking still considers strike distance, actual quoted spread, premium affordability and freshness. This provides horizon choices; it does not guarantee that the selected trade uses the target expiry.
- **QQQ feedback:** Earlier-rule and sustained-v3.1 totals are accumulated independently of the recent ring. The active entry is retained for attribution even if crypto activity evicts its original event. Both the dashboard and AI routing use these full-ledger totals. Individual recent execution details can still lack their original paired event; that no longer removes the trade from aggregate totals.
- **Integrity:** Startup rebuilds the cohorts in bounded pages from the durable ledger through the checkpoint watermark and verifies entry/exit identity, price-derived P&L, fees, counters and the active QQQ position. Missing or inconsistent execution history rejects startup. Unknown entry-rule labels occupy a separate bucket. An inconsistency during execution marks the totals incomplete and latches the existing storage-failure gate, blocking new entries until recovery.

Checkpoint version **5** appends the cohort state while retaining the exact version-4 prefix. Exact v2/v3/v4 checkpoints migrate without resetting cash, positions, policies, lifetime results, risk peaks or daily-risk deadlines. Strategy version remains 3. The 10% daily paper drawdown setting is preserved.

## Verification

The final Docker build passed core and codec tests, warnings-as-errors compilation, and AddressSanitizer/UndefinedBehaviorSanitizer checks. The PostgreSQL suite passed v2/v3/v4 migration, v5 restart, preservation of daily-risk state, open-entry ring eviction and rejection of incomplete ledger history. Cohort test schema: `nova_cohorts_8_1797981899295` in `flux_test`. Dashboard JavaScript syntax and diff whitespace checks passed.

Core regression coverage includes SPY call/put fills for both agents, frozen-threshold cancellation, preservation of intent metadata, and fill-time feature refresh. Cohort tests cover event-ring eviction, active-entry retention, duplicate/mismatched events, unknown rule labels, failure latching and checkpoint layout migration. Discovery tests cover near/target candidates, duplicates and sparse lists.

The production checkpoint and execution ledger were copied into isolated schema `nova_options_v5_fixture_20261222` in `flux_test`. Migration, persistence and a second restore preserved cash, positions, all agent statistics and daily-risk state. The full historical QQQ totals were recovered:

| Cohort | Deterministic closes / net | AI closes / net |
|---|---:|---:|
| Earlier entries | 5 / -$91.7420 | 4 / -$71.4400 |
| Sustained entry v3.1 | 23 / +$66.8388 | 23 / +$96.7632 |

The migration backup is `data/nova-before-options-v5-20261222.dump`, a consistent checkpoint/ledger backup. It does not include sampled-market or equity tables. A rollback must coordinate the binary and checkpoint/ledger state and account for events after the backup; an older binary cannot read a v5 checkpoint.

Discovery changed the available contract universe, so subsequent performance should be evaluated separately from the earlier next-day-only sample. No new stop, profit-target, directional filter or signal threshold was fitted to the short sample. The changes establish execution consistency and durable attribution, not a demonstrated profitability improvement.

## Deployment

The existing paper service was updated and verified at **2026-12-22 23:25:28 UTC**. It reported healthy streams/storage, an unhalted account and no open option positions. The database persisted checkpoint version 5, **1,039,168 bytes**. Before/after cash, positions and all agent counters reconciled with zero intervening events. The 10% daily-risk setting, renewal deadline, risk peak and historical maximum drawdown were retained.

The deployed API's full-ledger QQQ cohorts reconcile to all 55 historical closes: nine earlier closes / -$163.1820 and 46 sustained-v3.1 closes / +$163.6020. Discovery returned December 23 and 24 contracts for SPY, and December 23 and 28 contracts for QQQ. The options session was closed; the new SPY fill checks have regression coverage but have not yet been observed in a new live session.

[Deployment and reconciliation receipt](spy-qqq-fixes-2026-12-22.json).
