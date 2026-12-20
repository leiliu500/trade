# Meridian

Meridian is a C11 simulator for Kraken's USD linear Bitcoin and Ethereum perpetuals. It uses public market data, needs no exchange credentials, and has no exchange order interface. The dashboard compares a deterministic research coordinator (zero LLM tokens), an OpenAI research agent, and a separate reference baseline in paper trading. A fourth, independent account supports discretionary manual paper trades.

## Baseline replay comparison

Two December 19, 2026 public Kraken streams were replayed in receipt order with the original pressure strategy and the fixed six-signal baseline. Both used $10,000 of simulated collateral, 5 bp fees per side, 1 bp slippage per side and a minimum 120 ms order delay. Both ended flat. Net P&L includes fees and funding.

| UTC start | Messages | Prior closed | Prior P&L | Baseline closed | Baseline P&L |
|---|---:|---:|---:|---:|---:|
| 07:26:17 | 461,431 | 2 ETH | −$5.21 | 0 | $0.00 |
| 07:48:32 | 548,979 | 1 BTC | −$3.03 | 1 BTC | −$3.03 |

On the first recording all four baseline orders lost confirmation before filling. In the second, one BTC long opened and exited at the time limit. Raising slippage to 2 bp per side and the delay to 250 ms resulted in zero baseline fills on either recording.

**The model has not demonstrated profitability.** Of six completed 30-second checks with positive net projections, all six lost money. These hypothetical checks include setups filtered out by other rules. The two short, nearby samples collected during development cannot establish a predictive advantage. See the [comparison, settings and input digests](checks/signals-replay.json) and [original baseline result](checks/replay-results.json). Raw streams are excluded from Git.

## Run

Docker Compose v2 is required. On a fresh installation generate a private database password once, in the project root.

```sh
umask 077
openssl rand -hex 32 | sed 's/^/LEDGER_PASSWORD=/' > .env
openssl rand -hex 32 | sed 's/^/RESEARCH_CONTROL_TOKEN=/' >> .env
# Add OPENAI_API_KEY to .env using your secret manager or editor.
docker-compose up -d --build
docker-compose ps
```

Keep the existing .env when restarting an installation. The PostgreSQL volume keeps its original password. The dashboard is served on [port 3001](http://localhost:3001/). Read-only dashboard and state endpoints are unauthenticated. Control updates require the operator token. The API exposes /api/state for the last committed account, signal readings and recent events and /healthz for storage readiness. The online and per-market ready fields report market readiness separately. PostgreSQL is internal to the Compose network.

Each launch starts **four fresh, independent paper accounts**: reference baseline, deterministic coordinator, LLM agent, and manual discretionary. Each has the same configured deposit. These are alternative benchmarks; do not sum their balances or P&L. Prior runs remain in PostgreSQL, including their final positions and valuations. Restarting does not create closing fills or carry positions over. The desk has no automatic restart, so a failure cannot silently reset a risk halt. To stop use `docker-compose down`. To inspect results use

```sh
docker-compose exec -T ledger psql -U meridian -d meridian -c "SELECT id,status,snapshot->>'pnl' AS net_usd FROM runs ORDER BY id DESC"
docker-compose exec -T ledger psql -U meridian -d meridian -c "SELECT run,sequence,detail FROM journal ORDER BY run DESC,sequence DESC LIMIT 20"
```

## Manual paper trading

Open **Manual paper trading** at the top of the dashboard. Enter the same operator token used by research controls. Each BTC/ETH card has **Buy / Long**, **Sell / Short**, **Close position**, and **Cancel entry** controls. Buy/Sell shows a cost estimate and requires confirmation within ten seconds. USD size is a notional ceiling, not collateral or a guaranteed fill. Close reduces an existing position; Sell opens a short only while flat. Cancel applies only to pending entries; protective exits cannot be cancelled.

Manual instructions bypass strategy profitability and promotion gates, as explicitly selected by the operator. They still enforce fresh market data, a spread no greater than 3 bp, available depth, contract lots, maximum size, risk sizing, margin, cooldown and account halt limits. Both directions use the common delayed-fill, fee, slippage and funding calculations. Stop (24 bp), target (45 bp), trailing stop and maximum hold (180 seconds) exits remain automatic. Risk limits do not guarantee an exit price. Account balances and journals are separate from automated results. Select **Manual paper** in the ledger to inspect or export its fills and request IDs.

Authenticated endpoints use `Authorization: Bearer <operator token>`:

- `GET /api/manual/quote?symbol=PF_XBTUSD&side=buy&usd=25`: estimate, current run, quote timestamp and expiry. Also supports `PF_ETHUSD` and `sell`. Available margin or risk sizing may reduce the actual fill.
- `POST /api/manual/order`: JSON with current `run`, a unique `request_id` (16–64 letters, digits, underscores or hyphens), `symbol`, and `action` (`buy`, `sell`, `close`, `cancel`). Buy/Sell additionally require numeric `usd` and the preview's `quote_ms`. Close/Cancel omit both.
- `GET /api/manual/order?run=<run>&request_id=<id>`: durable command receipt. HTTP 202 means received, not filled. Follow `status` and the manual account state. `exit_fill` may represent a partial reduction; inspect remaining units.

Retries must use the identical request ID and payload. Reusing an ID with different instructions returns 409. The browser retries an uncertain request with its original ID. An acknowledged pending entry can be cancelled while its fill is being checked. Requests are stored before entering the market-loop queue; commands older than five seconds and previews older than ten seconds are rejected. Unexecuted orphan receipts expire. A restart abandons previous pending receipts and starts a fresh paper account; it never replays those commands. The operator token stays in page memory only. Use a trusted local connection or HTTPS.

`manual_accounts`, `manual_commands`, and `manual_journal` retain separate account state, command receipts and accounting events. Run `checks/manual-audit.sql` using the ledger psql connection for a read-only report. `checks/manual-browser.cjs` checks authentication and the UI; explicitly setting `PAPER_TRADE_TEST=1` additionally opens and closes $25 BTC long and ETH short paper positions in a flat manual account. These are execution checks, not evidence of a profitable strategy.

See [the December 20 zero-trade audit](checks/zero-trade-2026-12-20.md) for the automated-account findings before this feature.

## Independent BTC and ETH research

Open [Research benchmark](http://localhost:3001/#benchmark) to compare both research accounts and [Strategy research](http://localhost:3001/#research) for four separate engine/asset trials. `dual-research-7` trains distinct BTC and ETH models within each coordinator. BTC and ETH share collateral only within their own account. The reference account continues the original baseline; research accounts trade only approved research models, without a baseline fallback.

### Two active research approaches

Both are enabled on first installation. A single background worker coordinates separate engine/asset state; it does not put API calls on the market event loop. The LLM is one reusable agent implementation invoked with asset-specific knowledge and memory, rather than two services competing for an API budget.

- **Deterministic:** reproducible candidate selection, numerical evaluation tools, and structured PostgreSQL experiment memory. Eighteen slots cover the new families and both horizons; up to 12 more slots favor positive prior training winners and neighboring configurations; a permutation fills the remaining 48-slot allocation. This code path never calls OpenAI and uses zero LLM tokens. Its policy is documented in [research/deterministic.md](research/deterministic.md).
- **LLM agent:** OpenAI Responses function calling selects candidate configurations, calls `evaluate_candidates`, observes the numerical result, and can refine its selection or `finish_research`. [research/agent.md](research/agent.md) supplies the research instructions and candidate knowledge. Only these two bounded tools are exposed. The agent cannot place orders, run commands, change risk gates, choose a different test winner, or read future validation data.
- **Comparable experiments:** the same chronological batch, candidate catalog, maximum 48 distinct configurations per checkpoint, numerical fitting, execution costs and validation gates apply to both. The LLM may choose fewer candidates. Each benchmark account receives the same live feed, with independent positions, cooldowns, drawdown halts and journals. Early previews cannot trade. Compare forward closed trades, P&L, drawdown and API-adjusted results over the same run; a quiet account is not a profitable strategy.

Memory is scoped by engine, asset and execution context and ends strictly before the current batch starts. Durable candidate plans replay after restart without repeating a completed API decision. Both engines consume the same completed holdouts. Disabled or failed research is recorded as **not evaluated**, never as a profitable zero-return candidate. A disabled engine that missed training waits for an eligible training checkpoint/batch when enabled again. Updating settings retries a failed current training checkpoint using only its historical training prefix.

### Runtime controls and costs

Open **Research controls** on the dashboard. Supply `RESEARCH_CONTROL_TOKEN` from the server's private `.env`, select either engine independently, and apply. Changes persist in PostgreSQL and take effect without a process restart or balance reset. Disabling stops new research/API requests and entries, cancels pending entries, and continues managing open positions. An in-flight provider request may already incur a charge before cancellation. The token is retained only in page memory until reload; credentials are never returned by state endpoints or stored in browser storage. Use HTTPS or an SSH tunnel for remote administration.

`GET /api/research/control` returns sanitized settings. `POST /api/research/control` accepts JSON with `Authorization: Bearer <operator token>` and supports `deterministic_enabled`, `llm_enabled`, `model`, `max_calls_per_day`, `input_usd_per_million`, `cached_usd_per_million`, `output_usd_per_million`, and a write-only `api_key`. A replacement key is stored mode 0600 in the `agent_secrets` Docker volume and takes precedence over the environment key. Keys and authorization values never enter database audits, source control, or dashboard responses.

The default model is `gpt-6.1-terra`. Each checkpoint permits at most three requests and 1,500 output tokens per request. A durable rolling 24-hour cap defaults to **48 API requests across both assets**, adjustable from 1 to 200. Failed requests also consume the application cap; a restart does not reset it. There is no automatic fallback that relabels deterministic output as an LLM result. Credential, budget, API and malformed-tool failures leave a visible status and prevent that checkpoint from supplying a model.

Actual input, cached-input and output token counts are recorded per request. Default cost estimates are $1 / $0.05 / $5 per million respective tokens; set these to your applicable provider prices. Costs are estimates, not invoices. Cached tokens are a subset of input tokens. Unknown charges after a transport failure or interruption remain unpriced, and after-API P&L is unavailable until reconciled. The LLM path is **not token-free**. The deterministic path is token-free but still uses compute and storage. Prior research costs remain attached to their original run when a durable plan is reused.

Useful audit tables: `coordinator_trials` (engine/asset experiments and plans), `coordinator_windows` (shared consumed holdouts), `agent_calls` (token and cost records), `research_control` and `research_control_audit`, `benchmark_accounts` and `benchmark_journal`. `/api/state` exposes `benchmarks[]` with account state, per-market coordinator status and API usage. The ledger account selector and CSV export distinguish reference, deterministic and LLM activity.

### Diagnosing zero trades

The dashboard's **Why trades are blocked** section shows a separate live and training funnel for each engine and asset. Stages are usable model inputs, predictions exceeding the full cost threshold, entry signals, flat/eligible entry checks, queued orders, fills and completed round trips. A model that has not passed promotion is explicitly counted as `no_validated_model`. Disabled research, missing market/input/horizon history, unavailable flow/size, funding rollover, absorption, insufficient range, weak prediction, replay exit reserve, existing positions/orders, cooldown, risk halt and collateral checks have separate counters.

Each evaluation records its first blocking gate. Blockers plus entry-ready checks reconcile to total evaluations. These are repeated event-time checks, not independent trade opportunities or elapsed time. Signal checks are recorded before replay exit-reserve and account gates; order/fill counts come from the execution ledger. A queued order may fill on a later evaluation, so the displayed sequence mixes check counts and order counts. Cancellations and size/margin rejections include reason breakdowns. Clearing a pending entry on a replay gap or risk halt is now included in cancellation accounting; entry/exit behavior and selection/promotion requirements are unchanged.

Training diagnostics cover **every requested candidate**, including fewer than 60 fitting labels (not evaluated) and invalid replays (gap while exposed, risk halt, incomplete funding, open position at the end, or nonfinite equity). Aggregate training counters include invalid replays and repeated use of the same frames across different candidates. Their fills and profits are hypothetical, never live account results. A positive training result is counted as profitable only when the replay is valid and has completed trades; it does not imply approval.

`markets[].opportunity_funnel` contains live counters. `markets[].research.search` and `horizons[].search` contain aggregate training diagnostics; each candidate's full score and funnel are persisted in `coordinator_trials.result.candidate_audit`. Zero-count blocker/reason entries are omitted. The read-only endpoint `GET /api/research/candidates?engine=deterministic&symbol=PF_XBTUSD` returns the latest persisted checkpoint for that engine/asset; use `llm` and/or `PF_ETHUSD` for the others. It returns HTTP 202 while waiting for the first checkpoint and 400 for invalid selectors. The expandable dashboard table and CSV show each candidate's status, labels, cost passes, signal checks, orders, fills, completed trades and blocking gate. Detailed candidates are fetched on demand, outside the hot market loop and regular snapshot payload.

Saved experiment plans are replayed to reconstruct diagnostics after deployment, without an additional LLM request for those decisions. Historical runs recorded before these counters existed have no reconstructed live funnel. Applying this code requires one application restart; retained research frames/plans survive, while the existing fresh-paper-account restart policy still applies.

```sh
docker-compose exec -T ledger psql -U meridian -d meridian -P pager=off < checks/opportunity-audit.sql
```

The report includes all requested candidates and reconciliation checks. Supply `-v audit_run=8` to inspect a particular run. Full validation history remains untouched: these diagnostics do not lower costs, weaken profitability gates, or force trades.

### What the worker learns

A C thread with a separate PostgreSQL connection reads committed snapshots every 15 seconds. Starting after the 60-second warmup, a ready market contributes about one frame per second, even during periods with no trade. Each frame contains both ten-level books, timestamps, mark, funding, estimated cost, test size, baseline direction, eligibility, trailing price ranges and thirteen normalized inputs. Training and database operations stay outside the execution loop.

The inputs are signed flow, weighted depth, 15-second impulse divided by the larger of one basis point and the minute range, directional efficiency, depletion, impact in ticks, signed absorption, peer gap divided by 3 bp, and refill speed, plus momentum and directional efficiency over both five and fifteen minutes. Longer momentum is divided by the larger of one basis point and its matching trailing range. Each input is clipped to ±1. Missing optional inputs contribute zero. Longer policies wait for their full trailing window. The strategy fits a linear combination and thirteen additional formulas. For each additional formula the worker picks one input as the interaction variable and generates products of every input with its magnitude. For example, flow can have a different effective weight when depth imbalance is large.

Trailing extrema and price-path sums are cached once per second, with the current midpoint included on each message. A brief reference rollover freezes entries without discarding price history; a sustained gap or disconnect still resets the windows. The order delay, cost thresholds and risk limits are unchanged.

```text
predicted movement in bp = sum(x[j] * (weight[j] + abs(x[interaction]) * interaction_weight[j]))
```

Each fit uses ridge regression without an intercept, with a diagonal penalty of 0.02 times the number of labels. A label is the subsequent midpoint return in bp, capped at ±90 bp. Labels must finish inside training, with at most 1.5 seconds of overshoot, a fresh ending book and no gap longer than 2.5 seconds. Labels can overlap. They are not independent trades. At least 60 labels per horizon are required for a fit.

The catalog contains 456 configurations per contract: 420 existing microstructure configurations and 36 new trend, breakout and mean-reversion configurations. The new families each use 300- and 900-second horizons, three extra entry buffers (0, 2 and 5 bp) and two stop scales (0.5 and 1.0). Each coordinator selects at most 48 per checkpoint. This is a bounded search over generated combinations of existing measurements. No new C code is generated or executed. The API and dashboard show the training leader for each horizon, activity and profit qualification separately, and invalid replay counts. A quiet window can still yield no qualifying candidate.

### Selection and paper activation

1. The first 14,400 samples train the model (about four hours). Intermediate fits at 900, 3,600 and 7,200 frames are previews. The final training fit freezes coefficients and contract specifications. Configurations meeting the horizon-specific activity requirements below rank ahead of less active ones. Within a group, training profit minus maximum drawdown in dollars determines rank.
2. Only the winner can reach the later tests. It needs at least 300 labels, the training activity requirement, and positive profit after the drawdown deduction. If every enabled engine completes training and fails these requirements, the coordinator records the rejection at 14,400 samples and starts the next experiment immediately. It does not wait another four hours for validation that those candidates cannot pass. A provider error is not a failed strategy; an eligible candidate in either engine still receives both full unseen folds. A 28,800-frame batch (about eight hours) spanning more than ten hours is rejected for poor coverage. Zero trading never qualifies as profitable evidence.
3. The two subsequent blocks of 7,200 samples each are evaluated separately. In both, the winner must meet its horizon-specific trade and quarter requirements, remain below half the drawdown halt, and earn more than the better of zero and the baseline, plus 2 bp per trade on the maximum position value. The same requirements must pass with slippage increased by 1 bp per side and delay raised to at least 250 ms. Stress costs affect both the candidate's entry threshold and fills. The baseline comparison reuses its recorded decisions with stressed execution. No alternative winner is selected after seeing test results.
4. A completed trial is saved before publication. A model is adopted only when its contract is flat with no order pending. A failed challenger leaves an incumbent model in place until its evidence expires or fails a forward review. New coefficients still require a flat account; a review of unchanged coefficients can update eligibility while a position is open. Each trial consumes a distinct batch: failed training consumes only its training prefix; a candidate admitted to validation consumes the complete training/test batch. The next starts with the next available sample. An approved model expires three hours after its last test observation. The worker reviews the frozen model on each next 7,200 fresh samples (about two hours), using the same activity, profit, baseline and stressed-execution gates. A pass renews the evidence timestamp and keeps the latest two disjoint test folds; a failure stops new entries. Missing evidence cannot extend the three-hour lifetime. Open trades retain their original stop, target and time limit. These numerical reviews use no LLM tokens. New candidate research continues independently; its training can overlap the incumbent's forward monitoring, but each challenger still needs its own later unseen tests.
5. Restarting still starts a new paper account, but compatible unfinished research is reconstructed from persisted frames across runs. Frames must match research version, indicator schema, all execution/risk settings and contract terms. A model cannot be promoted or remain active against different contract terms. Completed test blocks are not reused as training data in subsequent batches for that context. Version-5 research contexts include the new family inputs. Earlier contexts remain available for audit but cannot supply live version-5 training or promotions. Old results remain in PostgreSQL for audit. Approved models and failed forward reviews are recovered from `active_research_models`, with append-only evidence in `model_reviews`; restarting does not reset model expiry. Qualification policy 2 has a durable activation time in `qualification_versions`: compatible prior training is retained, while initial validation uses only quotes after that time. Older qualification approvals are not grandfathered in.

Qualification policy 2 uses the same requirements for BTC and ETH, applied to independently fitted models:

| Holding horizon | Training trades | Trades per test or forward review | Active quarters per window |
| --- | ---: | ---: | ---: |
| 30, 90, 180 seconds | 12 | 4 | 4 of 4 |
| 300 seconds | 8 | 3 | 2 of 4 |
| 900 seconds | 4 | 2 | 2 of 4 |

The policy reduces the frequency requirement for slower strategies; it does not lower cost, net-profit, drawdown, fresh-data or execution requirements. Zero-trade evidence still fails.

Activity thresholds, two later test periods and execution stress reduce some failure modes, but they are not a statistical correction for searching a 456-candidate catalog. These are short paper experiments; longer forward validation is still needed before claiming an edge.

The first version-4 offline evaluation used 21,165 legacy frames per asset, with
longer features reconstructed from preceding sampled books. Its selected BTC
15-minute candidate closed one training trade for +$2.57 after costs; the selected
ETH candidate closed none. Neither met activity requirements, and there was not
enough history for the full validation batch. Some longer-horizon replays were
invalid because exposure crossed gaps. These are training results, not evidence
of an edge. Full scores, assumptions and input digests are in
[the recorded evaluation](checks/research-v4-results.json).

Each score uses an isolated paper account and the live engine's depth walk, order delay, slippage, adverse rounding, fees, funding, margin, liquidation, cooldown and exit logic. The last part of each block is reserved for exits. An open position at the boundary, a gap over 2.5 seconds while exposed, a halt or incomplete funding invalidates that simulation. The sampled comparison can miss subsecond moves and can delay or cancel a fill differently from live execution. It also omits competition for collateral across contracts. A passed test is a paper experiment, with no guarantee of future returns.

### Active rules and audit

An adopted model takes direction from the signed prediction. It requires a recent trade, fresh usable depth, spread at most 3 bp, nonzero test size, no imminent funding rollover, and absorption below 0.8 in that direction. The prediction magnitude must exceed costs plus the selected buffer. Cost includes adverse funding for the selected holding period. Range must cover costs and the target must exceed costs. The stop is the selected trailing range times the selected scale, bounded to 10–24 bp. Policies of 30–180 seconds use the minute range; 300- and 900-second policies use the five- and fifteen-minute ranges respectively. The target is twice that stop, capped at 45 bp. The risk budget uses this stop at entry. The original 30-second and 60-second observations continue to describe the baseline. Its recent-return pause applies to baseline decisions only.

The API exposes `markets[].research` for current progress, `last_trial` for the latest applied decision, `adaptive` for the current strategy, and `position_model` for an open position. Coefficients, test outcomes and active exit limits are included. For model-driven decisions, the ledger estimate shows the absolute predicted move minus the full threshold. CSV includes the model timestamp, predicted move and threshold as separate columns. The LLM coordinator uses OpenAI; no exchange credentials or exchange order endpoint are used.

`markets[].decision` reports the active strategy, current signal direction, account action,
baseline outcome pause, and per-contract counts of queued, cancelled, rejected and filled
entries. These counters survive feed reconnects and reset with each new paper account.
Exit fills can include partial reductions and are separate from completed round trips.
The existing `markets[].trades` field counts incoming exchange trades, not this account's executions.
Cancellation events name the gate that lost confirmation.

To audit the latest run directly from committed database records, including model promotions,
actual fills and blocking gates, run the read-only report below. Add `-v audit_run=4` to
inspect a specific historical run. Gate counts are sampled observations, not time percentages.

```sh
docker-compose exec -T ledger psql -U meridian -d meridian -P pager=off < checks/trading-audit.sql
```

```sql
SELECT run, engine, symbol, to_timestamp(through_ms / 1000.0) AS last_sample,
       result->>'reason' AS decision, result->>'candidates' AS candidates,
       result->'training' AS training, result->'validation' AS validation
FROM coordinator_trials ORDER BY through_ms DESC LIMIT 12;
```

## Price-window strategy families

The operator authorized broader strategy research after a training-only check of all 420 original candidates found no candidate meeting both activity and profit requirements. See [the coverage results](checks/zero-trade-coverage-2026-12-20.json). Manual paper fills do not satisfy the automated objective.

- **Trend:** forecast-direction momentum of at least 0.2 of the trailing range and directional efficiency of at least 0.25.
- **Breakout:** current midpoint beyond the high or low of the completed trailing window, with momentum in the forecast direction.
- **Mean reversion:** midpoint at least 0.2 of the trailing range from the completed rolling mean, with a 15-second reversal toward that mean.

Each family fits its own signed future-return regression per asset. Inputs use only completed price seconds plus the current quote; the current quote cannot change the historical boundary or rolling mean. Missing 5-/15-minute history blocks that horizon. New families require fresh executable quotes and costs but do not inherit the short-horizon baseline continuation projection or last-trade requirement. The original microstructure candidates retain their original eligibility rules.

All families retain net-prediction-above-cost, range-versus-cost, funding, latency, sizing, margin, stop, target, drawdown and chronological promotion checks. An above-cost forecast that disagrees with the family's setup is blocked. No unqualified model trades in benchmark accounts. Activity requirements now depend on the holding horizon as documented above. Profit above drawdown, two later holdouts and stressed execution remain mandatory.

The dashboard and candidate CSV identify each candidate's family. Research state also exposes per-family requested/evaluated/filled/profitable counts. Both coordinators keep the same 48-candidate budget. New version-5 price features require fresh compatible history; this deployment starts a new research batch. Full evaluation still requires 28,800 samples (roughly eight hours after warmup), and can still reject every candidate. Neither activity nor profitability is guaranteed.

## Data and baseline decisions

- [Unified WebSocket](https://docs.kraken.com/exchange/api-reference/unified-websocket) supplies [ten levels of depth](https://docs.kraken.com/exchange/api-reference/unified-ws/book), [taker trades](https://docs.kraken.com/exchange/api-reference/unified-ws/trade) and hourly funding references. Each book update applies all changes before truncation and [CRC32 validation](https://docs.kraken.com/exchange/guides/websockets/book-checksum-v2). Invalid books trigger reconnection. The two contracts currently use decimal power-of-ten ticks and lots. A size or tick change stops the process for review.
- The REST worker loads [instrument specifications](https://futures.kraken.com/derivatives/api/v3/instruments) hourly. New positions require active specifications younger than three hours, an online exchange, current funding and mark and book ages under four seconds. Missing data cancels new entries. A sustained market interruption requests an exit when depth is available again.
- The baseline targets a 45 bp move and requests exits at a 24 bp loss, a 12 bp reversal after a gain of at least 24 bp, opposing confirmation, or 180 seconds. The cooldown after closing is 45 seconds. Gaps and depth limits can increase actual losses.

## How baseline signals drive paper trades

The strategy `perpetual-flow-2` recomputes both markets on each public message and idle evaluation. Each contract has its own flow, prices, depth, recent outcomes and cooldown. Only the lead-lag calculation reads the other book. Signals use local receipt time, with exchange timestamps checked separately for freshness.

The base setup compares the current and four preceding UTC seconds of signed taker volume with a five-level book imbalance weighted by inverse level rank. It requires a spread of at most 3 bp, a trade in the last 1.8 seconds, at least two lots and the previous minute's average five-second volume, a flow imbalance of at least 50%, a depth imbalance of at least 10%, a 15-second impulse of at least 2 bp and directional efficiency of at least 0.45. Efficiency divides displacement by total absolute price travel using completed seconds and the latest mid. The signals must agree on direction.

Each market keeps 64 slots holding the latest book in each 100 ms interval. Historical lookups use samples at or before the requested time with at most 500 ms of additional age. Disconnections clear the windows. Trading requires 60 seconds of warmup, a current book no more than 500 ms old, an available two-sided test size and usable depletion and absorption histories. Missing peer and recovery data have zero weight and appear as null in JSON.

| Signal | Measurement and use |
|---|---|
| Liquidity depletion | Fraction of top-five ask volume lost minus the corresponding bid loss, divided by elapsed seconds over roughly one second. A positive value favors longs. Changes include cancellations and price levels shifting in and out of view. |
| Price impact | Buy minus sell VWAP cost beyond the best quote in bp. The test walks both sides at the same whole-lot size, limited by max trade value, contract maximum and 10% of displayed depth on each side. Divide by one tick in bp and clip to ±1. Positive means buying moves through more price levels in value terms. |
| Aggressive trade absorption | Signed flow imbalance times relative volume capped at one, discounted by favorable five-second movement up to the larger of 1 bp or two ticks. Absorbed buys weigh against longs and absorbed sells against shorts. A score of 0.80 or higher in the taker direction blocks entry. |
| BTC–ETH lead-lag | Compare the peer return from three seconds ago to one second ago with this contract's return from three seconds ago through now. Retain only the unmatched part in the peer direction. Ignore peer moves under 1 bp, mismatched starting times over 100 ms apart and peer books older than 500 ms. Divide the gap by 3 bp and clip to ±1. This assumes equal sensitivity. |
| Book recovery | A drop of at least 35% of a side's top-five volume in one update starts a timer until it regains 90% of its previous depth. A pending refill scores from 0 down to −1 over three seconds. Completed refills score from +1 immediately to −1 at the three-second timeout, fading to neutral over five seconds. Subtract ask from bid score and clip to ±1. |
| Net opportunity | Project the 15-second impulse in the flow direction over 30 seconds, scaled by absolute efficiency. Each of the five normalized signals adjusts that scenario by up to 5% in either direction. Cap the gross move by the minute range and 45 bp target. Subtract spread, both depth costs, two fees, slippage on both legs, two ticks for rounding and unfavorable funding over the maximum 180-second hold. |

The baseline net estimate must be positive and the last minute's range at least 1.25 times the cost estimate. The engine rechecks entry conditions throughout the simulated delay. The order size cannot exceed the tested size. Weights, horizons and cutoffs are hypotheses. The projection has no fitted probability or guaranteed return.

## Measuring projections

The dashboard and `/api/state` report current readings in `markets[].signal`. The account status in `markets[].gate` also includes open positions, cooldowns and risk stops. Journal entries record readings when orders queue, cancel on re-evaluation or open. The `Filtered` event samples rejected base setups while flat and outside cooldown, at most once per five seconds, repeating the same reason at most once a minute. The ledger CSV exports decision-time values.

Two independent checks use later order books, without placing orders or changing equity.

- A 30-second check follows the first base setup with a finite estimate in each group, positive or nonpositive, per contract. One check per group can be pending. Waiting for the configured entry delay, it prices both legs at the original test size and subtracts simulated fees and accrued funding. The exit uses the first eligible book at least 30 seconds after entry. Missing size, disconnections and timeouts count as incomplete. The `above_cost` and `below_cost` summaries report completed counts, profitable counts, incomplete counts, pending status and mean projected and observed returns. Both groups can include filtered setups. Concurrent checks can overlap, and missing data can bias means. These are hypothetical returns.
- A separate one-lot probe measures 60-second net returns of base setups. The first twelve observations form a simple mean, followed by an exponential moving average with weight 1/12. A nonpositive mean after at least twelve observations pauses that instrument's baseline entries while observations continue. Both checks avoid funding rollovers.

To review recorded checks by contract and projection sign, run this query in the Meridian database.

```sql
SELECT run, detail->>'symbol' AS contract,
       (detail->'signal'->>'net_bp')::float8 > 0 AS projected_positive,
       count(*) AS completed,
       avg((detail->'signal'->>'net_bp')::float8) AS projected_bp,
       avg((detail->>'return_bp')::float8) AS observed_bp
FROM journal WHERE detail->>'kind' = 'Forecast'
GROUP BY 1,2,3 ORDER BY 1 DESC,2,3;
```

## Execution and risk

All configurable defaults appear in [.env.example](.env.example). Fees are in basis points per side. The 5 bp taker assumption follows the [Kraken Pro futures schedule](https://www.kraken.com/pro/fees). The simulator applies an additional 1 bp of adverse slippage with adverse tick rounding. It waits for an exchange book timestamp at least 120 ms after the local signal, which conservatively includes transit time and clock skew. Orders can take up to 10% of displayed size per level and round down to whole lots. Exits can fill over several updates. There is no queue-priority or exchange matching simulation.

The account starts with $10,000 of USD collateral, a $1,000 position cap, 2× maximum entry leverage, a 0.2% sizing risk budget and a 3% peak-to-trough drawdown halt. These are simulation settings. Positive units are long and negative units are short. Opening deducts the fee and reserves margin. Closing credits signed price P&L minus the exit fee. Realized returns allocate entry fees proportionally. Exit equity estimates the remainder beyond visible liquidity at the last displayed price with modeled costs. It can overestimate a real exit.

Margin equity uses exchange marks plus unsettled funding. The engine applies the generic published margin band by marked position notional and reserves at least notional divided by the leverage cap. Maintenance breach halts the account and schedules a full unwind with an additional charge of half the base maintenance percentage. This simplified model omits region-specific tiers, partial exchange liquidation rules and insurance mechanisms. [Kraken contract details](https://support.kraken.com/articles/4844359082772-linear-multi-collateral-derivatives-contract-specifications) and [fee mechanics](https://support.kraken.com/articles/360048917612-fee-schedule) describe the underlying venue.

Funding accrues as negative signed units times the absolute USD hourly rate times elapsed hours. It settles hourly and on reductions. A missing rate interval flags incomplete accounting and halts entries. A late rollover update can fill the interval from the hour boundary.

## Verification

```sh
docker build --target compile -t meridian-tests .
docker run --rm meridian-tests make sanitize
node checks/browser.cjs
```

The image build runs accounting, data validation, funding and risk tests. The optional browser check needs Playwright with Chromium and a running service. To replay a new public sample, use Node 22+ for capture and keep the contemporaneous contract file alongside it.

```sh
curl -fsS https://futures.kraken.com/derivatives/api/v3/instruments -o /tmp/contracts.json
node checks/capture.mjs /tmp/session.ndjson 720
docker run --rm --network none -v /tmp/contracts.json:/contracts:ro -v /tmp/session.ndjson:/session:ro meridian-desk --replay /contracts /session
```

Replace `--replay` with `--study` to run the offline research comparison on the first 28,800 usable frames per market. The study reports its result in `markets[].research` without modifying the baseline replay balance or publishing a live model. A shorter tape can produce only a preview. The previously recorded version-3 results above used 650 and 475 research frames per asset and up to 180 configurations. Neither recording was long enough for a validation decision. The synthetic trend tests in `checks/model.c` exercise promotion, rejection, long-horizon entries, cost gates and causal trailing features separately.

`--frames instruments.json frames.ndjson` evaluates exported database frames without placing orders. Each line must contain `symbol` and `frame`, ordered chronologically per asset. Use contemporaneous specifications and matching execution settings. For legacy nine-input frames, it reconstructs longer features from preceding sampled books and reports the number of reconstructed frames. This is an approximation, not a replay of every live message, and cannot publish a model. Export a chosen run with:

```sh
docker-compose exec -T ledger psql -U meridian -d meridian -At -c "SELECT jsonb_build_object('symbol',symbol,'frame',frame) FROM research_frames WHERE run=4 ORDER BY ms,symbol" > /tmp/frames.ndjson
```

`make verify-db` builds the PostgreSQL integration check. Run `./verify-db` with ordinary `PGHOST`, `PGUSER`, `PGDATABASE` and `PGPASSWORD` settings. It uses session-local temporary tables and never starts a run or modifies the live ledger. It verifies recovery across runs, execution-context isolation, frozen checkpoints, exclusion of consumed holdouts, and independent model outcomes.

The replay consumes receipt milliseconds followed by raw WebSocket JSON, including decimal precision. It uses fixed contract specifications, processes one message at a time and marks any open position at the end. It has no independent idle timer or REST refresh. Live results can differ during gaps. A longer forward test should compare net returns and drawdowns on new quiet and volatile periods, with the rules frozen and multiple delay and slippage scenarios.

## Runtime

The C loop stores both books and rolling windows in fixed memory. The timing histogram covers the local decision and risk computation only. It excludes transport, JSON decoding, checksum validation, scheduling and simulated order latency. An asynchronous queue holds 32 account snapshots and the event ring holds 128 entries. A failed write or an overflow stops the service. A hard crash can lose uncommitted updates.

PostgreSQL persists the latest run snapshot and new events in one transaction roughly once a second. Detailed observations are recorded every five seconds and on events, with seven days retained. The options worker, endpoint and dashboard were retired. Existing installations retain their historical volatility table untouched. New installations omit that table. Research frames are pruned hourly at seven days of age. Each worker batch holds up to 28,800 frames per contract in memory. Run summaries, research trial records and journal events are retained indefinitely. The five-minute equity curve is cached in the service.

The early-training-rejection scheduler preserves version-5 research context and completed candidate plans. Deploying it reconstructs the unfinished batch without discarding compatible collected history. It accelerates replacement of failed hypotheses; it does not itself make a strategy profitable or force a trade.
