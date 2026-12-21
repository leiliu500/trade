# Renewable exploration allowances — v10 verification

Deployed 2026-12-21 at approximately 23:21 UTC. Execution remains simulated against live Kraken data.

## Change

The old lifetime exploration-loss threshold had stopped champion entries after $25.197456 of cumulative exploratory losses. V10 preserves that historical counter and gives BTC, ETH and SOL separate allowances of 0.05% of configured starting capital per 24-hour window ($5 each at $10,000). Exploratory positions remain capped at $50 with the current configuration.

Only losing exploratory champion closes spend these allowances. Profitable closes do not refill them; shadow trades do not spend them. An exhausted asset waits for renewal or qualifying execution evidence. Other assets retain their own allowances. Restarting preserves deadlines and spending; unused allowance does not accumulate. Losses from positions already open can exceed the remaining allowance. This is an entry gate, not a guaranteed maximum loss.

The existing 2% portfolio drawdown stop remains latched across allowance renewals. Signal requirements, policy validation, fees, execution simulation and asset independence are unchanged. Larger positions still require qualifying execution evidence. Renewed exploration permits further sampling; it does not establish profitable expectancy.

## Validation

- 580 C regression checks pass, including per-asset isolation, renewal boundaries, clock reversal, downtime, no restart refill, pending-order cancellation, migration and preservation of the portfolio stop.
- Deployment image builds successfully; its build runs the C tests and address/undefined-behavior sanitizers with leak checking.
- PostgreSQL integration checks pass on an isolated restoration of the current account backup. V9 checkpoint migration preserves the complete old state prefix.
- An isolated preview opened BTC, ETH and SOL champion entries. Restarting it retained account and policy activation timestamps, allowance activation/deadlines, lifetime losses and entry counters.
- Dashboard browser checks passed at desktop and mobile sizes: no JavaScript errors or horizontal overflow.

## Deployed execution evidence

The main system opened these new champion paper positions after migration:

| Asset | UTC entry time | Entry notional |
| --- | --- | --- |
| BTC | 2026-12-21 23:21:04.085 | $50.00 |
| ETH | 2026-12-21 23:21:04.091 | $50.00 |
| SOL | 2026-12-21 23:21:04.085 | $50.00 |

The first snapshot retained original account start `1797835713139`, $10,000 starting capital, policy activation `1797893991137` and $25.19745627975634 lifetime exploration losses. No account reset was performed. Schema version is 10; all market feeds were fresh and storage was healthy. Audit and capture drop counters were zero. Equity changed with the new simulated positions and their execution costs.

Pre-change source and database backups are stored locally in the ignored, protected `archives/pre-budget-v10/` directory.

Final post-warmup health check passed: ready, all markets fresh, PostgreSQL healthy, portfolio not halted, and AI memory complete. The temporary preview container was stopped and removed.
