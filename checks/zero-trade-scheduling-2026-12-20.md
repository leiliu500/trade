# Zero automated trading: scheduler correction

The run-11 audit still showed zero automated fills. At the initial check the current research batch had approximately 12,600 samples and had not reached its 14,400-sample final training checkpoint. The latest 7,200-sample ETH winners had three training round trips and approximately +$3.52, below the required activity. The latest BTC winners had no training fills. New price-window family predictions were below costs. These are training results, not live returns or validated profit.

A scheduling defect compounded failed research: even when every enabled engine failed final training qualification, the coordinator still waited for another 14,400 future samples before rejecting the batch. Those four hours could never rescue an already-disqualified training winner.

The correction uses the exact existing training-qualification function. When all enabled engines have completed training and none qualifies, it records terminal rejection at 14,400 samples, consumes only that training prefix, and starts the next experiment with later data. It does not inspect or reserve an unnecessary validation suffix. A qualifying candidate in either enabled engine still receives both complete unseen folds. A provider failure is not treated as a negative research result.

The checkpoint record can advance from preview to terminal rejection at the same timestamp. Previously completed results cannot be overwritten by that transition. Frame schemas, research context version 5, candidate plans, strategy rules, fees, risk, activity and profitability requirements remain unchanged. Existing compatible batch history resumes after deployment.

Verification:

- C build and the existing accounting, execution, research and promotion regressions passed.
- PostgreSQL tests used only session-local temporary tables.
- With failed training in both engines, the cursor stopped exactly at the training boundary, both decisions were unapproved, no validation ran, and the next experiment started on the next sample.
- One qualified engine prevented early rejection; a provider failure and two disabled engines also prevented it.
- Restart recovery preserved unused later data and replayed stored LLM plans without another API call.

This correction reduces the time between failed experiments from roughly eight hours to four. It does not establish a profitable strategy or make a zero-trade account successful. The automated-trading objective remains unresolved until a qualified strategy produces autonomous fills; profitability requires subsequent measured results as well.

Deployment verification: run 12 resumed the same context at 12,938 samples for both symbols and both engines, exceeding the 12,856 observed before restart. Existing experiment plans were replayed with no new run-12 LLM calls during recovery. Both containers were healthy and the deployed browser checks passed. Automated fills remained zero at verification; this is a scheduler correction, not a claim that autonomous activity or profitability has been achieved.
