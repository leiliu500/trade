# Authorized paper-account resume — 2026-12-22

The user requested that the system continue making new entries after its portfolio drawdown halt. The account was flat, healthy, and held $9,834.630330 in cash/equity. The explicit `resume-paper` command was implemented, tested, and executed while the paper service was stopped. No real broker execution is implemented.

The committed `PORTFOLIO` / `risk_resume` event is sequence **1276**. The risk reference peak changed from **$10,038.940280** to current equity **$9,834.630330**, and `halted` became false. The configured **2% drawdown limit remains active**. This permits a new risk window; it is not an automatic reset after every loss. Ordinary restarts do not clear subsequent halts.

Cash, initial capital, trade ledger, all performance counters and the previously recorded maximum drawdown of **2.035411%** were retained. With multiple risk windows, `max_drawdown_pct` represents the largest observed within-window drawdown; the retained equity ledger supports calculating drawdown across the full account history. Current `risk_peak` and `current_drawdown_pct` are exposed separately in the API and dashboard telemetry. The resume event appears under both dashboard tabs as an operator action.

## Verification

- Native core tests passed: refusal for active/pending positions, unhealthy storage, invalid cash and an unhalted account; retention of balances/history; qualifying entries after resume; and re-latching at the configured limit.
- Full Docker build passed core/codec tests and address/undefined-behavior sanitizers.
- Isolated PostgreSQL tests passed atomic resume-event/checkpoint persistence, restoration of the new peak/unhalted state, duplicate-resume refusal, and exclusive-lock protection, alongside existing migration/accounting checks. Test schema: `nova_verify_7_1797957746314` in `flux_test`.
- The production command was first checked while the service was running: it correctly refused the exclusive lock and changed nothing.
- After the authorized offline resume and restart, snapshot reconciliation passed cash, retained/closed positions and all agent counters. The service reported healthy streams/storage, `halted=false`, the new risk peak, zero initial current-window drawdown, and the retained historical maximum. Initial decisions were normal startup warmup, not risk-limit blocks. The QQQ sustained-entry revision remains active.
- Post-warmup observation confirmed a new ETH paper entry at event **1280**. Reconciliation passed across eight new events; the account remained healthy and unhalted. QQQ was evaluating signals normally and waiting for its threshold, rather than blocked by portfolio risk.

The machine-readable command receipt is [paper-risk-resume-2026-12-22.json](paper-risk-resume-2026-12-22.json). The pre-resume backup is ignored `data/nova-before-risk-resume-20261222.dump`. No new profitability claim follows from resuming eligibility.
