# Daily paper-testing risk limit — 2026-12-22

The user selected a **10% daily paper drawdown limit** to allow more entry testing after fixes. The setting was deployed and persisted in configuration event **1292**. Production verification reports `daily_risk_enabled=true`, `drawdown_limit_pct=10`, `halted=false`, healthy streams and healthy storage.

Renewal is eligible at **00:00 UTC each day**, beginning **2026-12-23 00:00 UTC**. The percentage measures peak-to-current equity drawdown within the risk window. At renewal, the engine waits until all positions and pending orders are cleared, storage is healthy and cash is positive. It then records one `risk_daily_reset` event, starts the new reference peak at current equity and clears the prior window's halt. Overnight positions retain their normal management; new entries wait during renewal. Pending entries crossing the boundary are cancelled at their next fill check or timeout. Missed days do not accumulate extra allowances.

The initial configuration retains the existing reference peak and open positions. Same-day restarts and repeated configuration of the same percentage do not grant another risk window. Configuration alone does not clear an existing halt. The default legacy account configuration remains intact; the explicit persisted daily override supplies the effective 10% threshold. Costs, sizing, per-position stops, session rules and QQQ entry qualification remain active. A threshold can be exceeded by gaps or delayed fills.

Cash, capital, cumulative P&L, all trade history, performance counters and previously observed maximum risk-window drawdown are preserved. The dashboard shows the 10% daily limit, UTC renewal schedule, next renewal, current drawdown and portfolio risk events. Historical maximum risk-window drawdown is distinct from full-lifetime equity-curve drawdown; the complete equity history remains available.

## Verification

- Native core tests passed for the effective 10% threshold, stopping after its breach, no pre-midnight renewal, one renewal per day, same-day re-latching, missed days, storage failures, zero cash, open positions, cancellation of queued entries, and resumed eligibility after the last overnight position closes.
- Docker build passed warnings-as-errors compilation, core/codec tests and address/undefined-behavior sanitizers.
- Isolated database tests passed v2/v3 migration to checkpoint v4, preservation of strategy metadata/positions/cash, daily-limit persistence, retained same-day halt, renewal persistence, no duplicate renewal after restart, exclusive ownership, and changed-economic-configuration rejection. Schema: `nova_verify_8_1797958279550` in `flux_test`.
- Production checkpoint migrated from **version 3 / 1,037,480 bytes** to **version 4 / 1,037,504 bytes**. Strategy version stays **3**, so existing position management, policies and outcomes are not mislabeled as a new trading strategy.
- Before/after reconciliation passed cash, positions and all agent counters across three new events. BTC, ETH and SOL positions remained open and accounted for. Post-deployment risk peak was $9,834.860134; current drawdown was 0.002667%; retained historical maximum was 2.035411%. These are point-in-time verification values, not expected returns.

The authorized command was `docker-compose run --rm --no-deps -T system daily-paper-risk 10` while the paper service was stopped. [Configuration receipt](daily-paper-risk-2026-12-22.json). Pre-migration backup: ignored `data/nova-before-daily-risk-v4-20261222.dump`. Older binaries cannot read the expanded checkpoint; rollback requires a coordinated checkpoint/ledger restore, not simply an image downgrade.

Daily renewal was exercised with simulated clock boundaries and persistence tests. No claim is made that the first production midnight renewal has already occurred.
