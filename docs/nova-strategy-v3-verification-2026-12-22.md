# Strategy v3 implementation and deployment — 2026-12-22

Deployed to the existing `flux-system-1` service and port-3001 dashboard. PostgreSQL, its volume, the venue-correct paper ledger, cash, positions, lifetime performance and risk state were retained. Crypto remains Kraken perpetual futures; SPY/QQQ remain Alpaca free IEX/indicative options. No live order adapter or OPRA subscription was added.

## Implemented changes

- Replaced shared entry formulas with independent market-family features: crypto cost-scaled displacement/path persistence/taker-flow response; SPY anchor acceptance/reclaim/range rejection; QQQ range expansion/directional efficiency/pullback resumption. Features sample at most once per elapsed second, with elapsed-time normalized noise. Static order-book imbalance alone cannot trigger entries.
- Replaced fixed 150-bps crypto targets with cost/noise-based targets and bounded adaptive stops. Reversal exits require minimum age and sustained contrary evidence; gaps or contrary observations reset confirmation. Hard stops, session exits, maximum holding time and drawdown checks remain active. SPY and QQQ have independent premium-management defaults.
- Freeze entry weights, threshold, model/revision and exit controls for every new position. New AI proposals affect future positions only. AI can now choose bounded reversal age, confirmation duration and target-cost multiple, with independent C validation.
- Added paired execution metadata: entry price/fee/time, policy, entry/exit features, holding time, estimated cost and observed net MFE/MAE. Favorable excursion is floored at zero. AI context includes actual position state and root-specific option candidates. Greeks/IV remain explicitly unavailable; they are not fabricated.
- Added lifetime-versus-v3 performance on the dashboard, market-specific feature names and versioned execution rows. Version-3 outcomes exclude retained v2 positions. V3 fee totals in the context cover completed trades; lifetime fees also include fees already charged on open entries.
- Added asynchronous PostgreSQL persistence of sampled quotes, displayed sizes, flow and features in `nova_market_samples`. The quote path uses a bounded ring, with no SQL or JSON allocation. This is at-most-one-per-second observation, not a tick-complete replay dataset; sequence gaps expose overruns.
- Replaced the synthetic `now - 1` session-open timestamp with Alpaca calendar hours anchored to the clock's timezone-qualified close. Observed IEX VWAP is single-venue and partial sessions are labeled; missing trade volume uses an explicitly labeled quote-average fallback.
- Added Kraken connection diagnostics and refreshed reconnect timing after synchronous connection callbacks to avoid stale-time unsigned subtraction.

Defaults and formulas are documented in [nova/README.md](../nova/README.md). These policies are experimental hypotheses, not established profitable strategies.

## Verification

- Docker build passed C warnings-as-errors, core/MessagePack tests and address/undefined-behavior sanitizers.
- Added regression coverage for frozen policies, transient versus persistent reversals, cost-aware targets, paired execution details, sampling cadence, stationary-book inactivity, bounded AI exit controls, and version-2 migration. Existing qualifying-path tests still enter trades, including calls, puts and short futures.
- Isolated `flux_test` database test passed v2-to-v3 migration, v3 checkpoint recovery, retained cash/open position/risk latch, event and sampled-data persistence, and rejection of changed account configuration. Verification schema: `nova_verify_8_1797919790283`. No production tables were reset.
- The production v2 checkpoint length was 227,056 bytes and exactly matched the retained ABI prefix. The new checkpoint is version 3 and 1,037,480 bytes. A pre-upgrade ledger/checkpoint backup is stored in ignored `data/nova-before-v3-20261222.dump`; it contains no API credentials. An older executable cannot read a v3 checkpoint; any rollback requires a deliberately coordinated database restore, not a blind container downgrade.
- Post-deployment reconciliation passed cash, retained-or-recordedly-closed positions and lifetime agent counters across nine new events. The v3 boundary is event sequence 622; no historical losses were erased.
- All three streams connected after deployment. Three crypto AI reviews validated with zero errors. Initial forward observation recorded two new v3 paper entries: one deterministic BTC entry and one AI SOL entry. This establishes functioning activity, not improved returns. The options session was closed; option entry behavior was verified with synthetic fixtures, not claimed as observed live-session performance.
- Playwright passed both tabs, distinct feature labels, strategy-v3 display, desktop/mobile layouts, no horizontal mobile overflow, expanded-details persistence, and disconnected-state display; no unexpected browser errors.
- One-million-quote benchmark: 413.1 ns average outer call, 376.9 ns average measured C decision path, 181,774 ns maximum observed. These synthetic measurements exclude parsing, TLS, network, snapshots, AI calls and fills; they do not imply nanosecond exchange execution.

## What remains unproven

The prior audit covered 140 closes and showed losses for both agents. Version 3 had no completed trades at the first recorded forward observation. No improved win rate or positive net expectancy can yet be asserted. Compare later, unseen v3 outcomes after all modeled costs, alongside turnover, average trade, profit factor, drawdown and activity. Free indicative option quotes cannot establish executable profits, and missing Greeks/IV limit contract-economic analysis. Sampled quotes cannot faithfully reconstruct every intrasecond stop, opportunity or AI decision.

API integration references: [Alpaca calendar](https://docs.alpaca.markets/us/reference/legacycalendar), [Alpaca option chain and indicative-feed limitations](https://docs.alpaca.markets/us/reference/optionchain).
