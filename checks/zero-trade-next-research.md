# Automated zero trading: findings and proposed research scope

The manual account verifies execution but does not satisfy automated activity or profitability. The automated objective remains unmet.

The December 20 run-10 audit found zero reference and benchmark fills. Neither engine had a promoted model. Across all stored runs, each engine/asset combination had one completed batch and zero approvals. The current unfinished batch recovered across the deployment; at the audit it had approximately 6,400 of 28,800 required frames. Waiting for completion is necessary for that batch, but cannot guarantee qualification.

An offline coverage check evaluated **all 420 existing candidates per symbol**, using only the first completed batch's 14,400 training frames. It used matching recorded contract specifications, unchanged fees, slippage, latency, sizing and risk limits. It made no API calls, used no validation data and placed no live orders. The machine-readable record is [zero-trade-coverage-2026-12-20.json](zero-trade-coverage-2026-12-20.json).

| Symbol | Training winner | Closed trades | Net after modeled costs | Activity gate | Profit gate |
|---|---:|---:|---:|---|---|
| BTC | 354, 900-second horizon | 2 | +$3.4304 | Fail: activity in 1 of 4 quarters | Pass |
| ETH | 372, 900-second horizon | 17 | −$15.5179 | Pass | Fail |

There were two profitable valid BTC candidate replays and none for ETH. Counts across candidates overlap the same market observations and are not independent evidence. No existing candidate satisfied both training gates. The 48-candidate search budget therefore was not hiding a qualifying training winner in this batch. This does not establish that future batches will fail, or that every execution and research path is defect-free.

## Authorized expansion

The operator subsequently authorized strategy expansion while preserving profitability and risk gates. Add explicit strategy families to research, with separate BTC and ETH fits and decisions:

1. Trend continuation using trailing 5- and 15-minute momentum and directional efficiency.
2. Breakout using completed trailing price ranges and directional confirmation.
3. Mean reversion using deviations from a completed rolling price reference and reversal confirmation.

Each family needs a documented entry hypothesis, directional prediction, maximum holding time and exit policy. A long-horizon family should define its own causal feature readiness rather than inherit the baseline's short-horizon continuation forecast availability. Fresh books, specifications, funding, executable depth, full costs and risk checks remain mandatory. Adding a family is a strategy change, not a proven defect correction.

Use the same bounded experiment budget for deterministic and LLM coordinators. Compare to the frozen current catalog and baseline. Rank candidates on training data only; freeze one winner before evaluating fresh, disjoint holdouts. Keep the existing minimum activity, profit, drawdown and stressed-execution promotion requirements. Do not repeatedly tune against the old consumed holdouts or promote based on these coverage results.

Success means autonomous paper orders fill, completed trades remain net profitable on unseen data, and the resulting qualified model reaches runtime decisions. A manual trade, a queued-and-cancelled order, a profitable training preview, or a zero-trade account does not meet those criteria. No result is guaranteed.

The coverage analysis itself did not change production. The authorized expansion is implemented as 36 additional candidates, a 456-candidate catalog, and version-5 feature/context isolation. Deployment requires fresh compatible history rather than treating old consumed data as unseen validation.
