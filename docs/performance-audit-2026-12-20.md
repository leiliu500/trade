# Paper performance and adaptive-review verification

Snapshot: **2026-12-20 23:20:47 UTC**, read from the running dashboard and
PostgreSQL. Market: **Kraken PF_XBTUSD linear perpetual futures**, simulated
execution. This system does not trade options or submit real orders.

## Observed performance

| Entry owner | Closed | Wins | Closed net P&L | Average net / trade |
|---|---:|---:|---:|---:|
| Deterministic Agent | 89 | 5 | -$4.531624 | -$0.050917 |
| AI Agent | 6 | 0 | -$0.619098 | -$0.103183 |
| Total | 95 | 5 | **-$5.150723** | -$0.054218 |

There was one open deterministic position. Balance was $9,994.821512 and equity
$9,994.883312. All-fill fees were $4.116025; fees belonging to completed trades
were $4.088264. Completed-trade gross price P&L was -$1.062400. All 95 exits were
decided by deterministic exit rules, including the exits of AI-owned trades.

The audit passed: entry/exit counts, closed net P&L, fees, position count,
entry/exit pairing, policy attribution, and cash balance reconciled. Cash is
checked independently as initial balance plus gross closed price P&L minus all
fees and accrued funding. No pairing errors were found. The live audit runs
again every thirty seconds. Supervisor audit numbers may trail the dashboard's
two-second account refresh.

**The observed strategy is losing money in paper trading.** Fees are a major
component, and gross price results are also negative. These short, shared-account
samples do not establish either agent's future performance. Trading P&L excludes
OpenAI API charges and does not model queue position or partial fills.

## First automatic policy trial

The review agent published policy **v1**, applied by the engine while flat at
23:14:23 UTC. It changed four allowed settings:

| Setting | Baseline | Trial |
|---|---:|---:|
| Pulse threshold | 0.25 | 0.35 |
| Pulse momentum weight | 0.65 | 0.55 |
| Pulse pressure weight | 0.35 | 0.45 |
| Historical size-memory weight | 1.00 | 0.80 |

The recorded preceding forty-trade baseline was -$2.331895, or -13.619385 basis
points of entry notional. At the snapshot, the trial had only **five** completed
trades, with **-$0.499167** net and **-18.007606 bps**. It remained **evaluating**;
it had not met the twenty-trade minimum, and no improvement had been established.
The automated retention and rollback rules are documented in the README.

The first model-generated observation included speculative wording about
filtering and memory. Those statements are hypotheses, not verified findings.
Reducing memory weight changes the strength of the historical win-rate size
adjustment; it does not increase learning speed. The reviewer prompt now states
this explicitly and requests concise measured observations. Original reviews
remain preserved in history.

## Verification completed

- C build, engine/CLI tests, AddressSanitizer and UndefinedBehaviorSanitizer.
- Eight supervisor unit tests for strict policy validation, API refusal/truncation,
  cost accounting, sample requirements, retention, loss and inactivity rollback.
- Eight PostgreSQL lifecycle tests using temporary tables and mocked model
  responses: application, persistent trial recovery, retention, rollback,
  rejection, accounting failure, and versioned operator restoration/locking.
- Dashboard HTTP tests and browser checks for live updates, policy versions,
  agent attribution, reconciled results, review history, CSV export, responsive
  layout, and offline/empty states.
- Actual OpenAI structured review, engine application acknowledgment, and restart
  recovery of policy v1 and its ongoing evaluation.
- Database privilege checks: the supervisor cannot update fills/account or read
  raw engine state; the dashboard cannot update policy control.

The engine, reviewer, PostgreSQL, and dashboard were running after deployment.
Dashboard and reviewer health checks passed. Dashboard remains on port **3001**.
