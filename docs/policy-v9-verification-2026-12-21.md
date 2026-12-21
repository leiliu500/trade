# Independent asset policy fixes — 2026-12-21

Deployed schema version 9 to the FLUX paper-trading service at http://18.145.50.118:3001/. No real exchange orders are enabled. The new experiments have not demonstrated profitability.

## Implemented behavior

- BTC, ETH and SOL have separate market features, signals, policy trials, execution calibration and AI contexts. ETH has no BTC relationship or other cross-asset feature. Only portfolio risk, account capital, execution infrastructure and storage are shared.
- Added decaying signed trade quantity at 15/60-second scales and persistent top-of-book pressure. A large trade now contributes proportionally to the new volume feature. The old count-flow signal remains the baseline control. Each asset retains different signal coefficients and baseline exit settings.
- Added a bounded policy registry: local baseline; volume/persistent-liquidity signals; and those local signals with patient exits. Patient exits keep protective stops, extend the hold cap and target by 1.5x, and omit the early signal-reversal exit. These variants begin in shadow trading, not automatically in champion execution.
- Lane 1 evaluates the candidate and lane 2 the frozen incumbent control at the same entry threshold. Discovery and a separate prospective validation period must both qualify. Each needs at least one hour, 30 candidate closes, positive net P&L and a two-standard-error margin exceeding both 2 bps and the control mean plus 2 bps. A nonempty control needs ten outcomes; an inactive control is compared with zero. Cohorts settle before transitions.
- Position sizing now uses actual closed shadow trades from the same delayed paper broker and exit rules. Net labels include fees, spread/slippage and funding. Duplicate/overlapping outcomes, legacy positions, forced replay-end liquidation and risk/storage-stop liquidation cannot train the new calibration. Old fixed-horizon labels no longer authorize sizing.
- Calibration uses a side/strength bucket with at least 30 closes, or the policy-wide outcome pool otherwise. It retains the latest 64 outcomes per pool, needs a mean-minus-two-standard-errors above 2 bps for configured sizing, and becomes stale after 24 hours without a close. This is approximate screening, not a statistical guarantee.
- Promoted deterministic policies roll back while flat if champion outcomes exceed a 0.2%-of-capital loss limit or average below -2 bps after 30 closes. Original portfolio protections remain authoritative.
- AI makes separate requests using only one asset's market, local trial results and filtered execution memory. Knowledge files are separate. Each asset stages and progresses independently; another asset's position or active trial does not block it. AI mixtures freeze underlying local policy versions while being tested. Memory retains up to 24 completed trades and three reviews per asset.
- The dashboard shows volume flow, persistent pressure, candidate names, discovery/validation phases, exhausted exploration budgets and latest champion/shadow entry times. The event journal records policy IDs, entry scores and feature snapshots.

## Preservation and migration

Explicit v7/v8-to-v9 migration retains the account prefix and initializes the new policy research separately. Existing positions settle before a new cohort starts. Old fixed-horizon calibration is retained only as historical checkpoint data and is ignored for new sizing. The original exploration loss counter is not reset.

Production comparison immediately before and after deployment preserved exactly: starting capital $10,000; equity $9,909.712163948467; net P&L -$90.2878360515333; original account start timestamp 1797835713139; champion trade counters and P&L; halted state; and exploration losses $25.19745627975634. The existing $25 exploration budget therefore remains exhausted. Shadow research continues; champion entries require qualifying execution evidence. The upgrade does not manufacture trades by clearing losses.

Backups: `archives/pre-policy-v9/source.tar.gz`, `database.dump` and the later `deployment.dump`. They are excluded from Git and database backups are mode 600.

## Validation

- **546 C regression checks pass**, including quantity weighting, all-asset independence, isolated AI input/memory, independent staging, discovery versus validation, failed-validation rejection, rollback, exact broker-to-calibration cost reconciliation, legacy-label exclusion and checkpoint preservation.
- Docker build passes AddressSanitizer and UndefinedBehaviorSanitizer with leak detection and strict compiler warnings.
- PostgreSQL integration tests pass; a restored production backup migrated in the isolated `flux_test` database and retained capital/equity/quote counters. Live preview also retained the exact exploration loss budget.
- Isolated v9 restart preserves exact equity, exploration budget, research epoch, trial IDs, candidate policy identities and discovery/validation phases.
- Desktop and 390-pixel mobile browser tests pass with no JavaScript errors or horizontal overflow.
- A separate temporary paper account completed **three real model requests**, one per asset, with **zero API errors**. Three independent proposals staged, and active policy revisions stayed at zero. None bypassed execution validation.

## Same-session replay comparison

Both engines replayed the identical recorded packet file with AI disabled. This was approximately 15 hours of market data and 159,326 quote events. Each offline run began with a fresh simulated account; the production account was not reset.

| Metric | Previous v8 | New v9 |
|---|---:|---:|
| Champion entries | 310 | 318 |
| Shadow entries | 3,058 | 2,677 |
| Net P&L | -$19.82 | -$19.32 |
| Maximum marked drawdown | $19.92 | $19.49 |
| Promotions | 0 | 0 |

The small difference is not proof of improvement or profitability. Both runs lost money, and no new candidate qualified. The new experiments remain in shadow evaluation. Full results are in `policy-v8-baseline-2026-12-21.json` and `policy-v9-replay-2026-12-21.json`. The later source changes after that replay added forecast provenance and regression checks without altering signal, fill, exit, selection or accounting behavior.

## Remaining limitations

This system still uses ticker/trade data rather than full L2 depth; execution is simulated and feed cadence remains around one second. Actual funding settlement, live broker reconciliation and maker queue execution are not modeled. Positive performance must be established across independent future sessions after trading and operating costs. Candidate/control outcomes and repeated trials can be correlated; the screening rules do not constitute formal statistical proof. The bounded registry does not autonomously rewrite its own code or invent unrestricted features.
