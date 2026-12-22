# NOVA performance and strategy audit — 2026-12-22

This is an audit of the deployed **Kraken perpetual-futures / Alpaca options** system, not the earlier Alpaca spot trial. The frozen snapshot ends at **05:46:05.935 UTC**, covering 3.39 hours of current-ledger activity. All 622 ledger events through its watermark were read; 140 completed trades were paired with their actual entry records. Every closed-trade P&L, win count, aggregate gross, and fee total reconciles with the dashboard. Open-position entry fees are excluded from closed-trade cost totals.

Analysis code: [analyze_performance.py](../nova/tools/analyze_performance.py). Machine-readable results and matched trades: [analysis JSON](nova-performance-analysis-2026-12-22.json). No deployed trading rules or account state were changed for this audit.

## Findings

Both concerns are supported. The deterministic and AI agents have negative net expectancy in this sample. SPY and QQQ use independent market data and different parameters, but their entry indicators are still the same three mathematical feature families used by crypto. That is not the distinct options strategy design originally requested.

| Agent | Closed | Wins | Win rate | Realized net | Gross after spread/slippage | Fees | Profit factor |
|---|---:|---:|---:|---:|---:|---:|---:|
| Deterministic | 98 | 9 | 9.18% | −$12.18 | −$3.08 | $9.05 | 0.224 |
| AI | 42 | 6 | 14.29% | −$2.86 | +$0.84 | $3.68 | 0.377 |
| Combined | 140 | 15 | 10.71% | −$15.05 | −$2.24 | $12.73 | 0.258 |

Funding adds $0.075 of modeled costs. Marked portfolio P&L, including the open position, is approximately −$15.06. Trading costs are simulated; AI/infrastructure expenses are excluded. Profit factor is total winning net dollars divided by total losing net dollars. The AI's better average in this sample is descriptive: the agents trade at different times and share allocation, so this is not a controlled comparison.

| Market | Deterministic wins / closes | Deterministic net | AI wins / closes | AI net |
|---|---:|---:|---:|---:|
| Kraken BTC perpetual | 2 / 31 | −$4.39 | 4 / 20 | −$0.41 |
| Kraken ETH perpetual | 2 / 37 | −$5.36 | 1 / 13 | −$1.24 |
| Kraken SOL perpetual | 5 / 30 | −$2.43 | 1 / 9 | −$1.21 |
| SPY options | 0 / 0 | $0.00 | 0 / 0 | $0.00 |
| QQQ options | 0 / 0 | $0.00 | 0 / 0 | $0.00 |

The options session was closed during this sample. There is no observed SPY/QQQ win rate to assess yet. Their problem here is an implementation/design finding, not an observed options trading loss.

## Why the current crypto policies lose

### 1. Reversal exits dominate the strategy

Of 140 exits, **137 were signal reversals** and three were profit targets. Reversal exits produced **−$19.33 net**; the three target exits produced +$4.29. There were no stop-loss or maximum-holding-time exits in this sample.

Median holding time was 165 seconds. Eighty reversal exits occurred within 120–180 seconds, close to the hard-coded two-minute reversal eligibility boundary. Median time from a close to the next same-market entry was 32 seconds, close to the 30-second cooldown. There were 106 direction switches among 137 consecutive same-market trade pairs; all 106 opposite-direction reentries occurred within 90 seconds.

The resulting behavior is repeated entry, short hold, reversed signal, exit and opposite-side reentry. The code's nominal 100-bps stop, 150-bps target and one-hour crypto holding cap do not describe most realized trades: the two-minute reversal rule normally decides their outcomes.

Evidence: `nova/src/engine.c`, `manage()` (target/stop initialization and reversal exit) and `decide()` (cooldown and new signal). This identifies the dominant losing mechanism, but **does not prove that delaying exits would have made the same trades profitable**. Longer holds can also increase losses.

### 2. Entry scores are not calibrated to the movement needed to cover costs

Default modeled round-trip crypto friction is approximately **10 bps fees + 4 bps adverse slippage**, before the observed bid/ask spread and funding. Entry eligibility compares a bounded, dimensionless score against .25 or the AI threshold. There is no estimate of an achievable price move over the intended holding horizon compared with those costs.

The trend feature divides the fast/slow mean separation by tick-return variation with a one-bp floor. It can become material on a very small mean separation; a large score does not establish an expected 14-plus-bps future move. Quote-return variation is also not normalized to a fixed observation interval, so the scale depends on message cadence.

Fees alone are $12.73 of the $15.05 net loss. Twenty positive-gross trades became net losers after costs. However, **105 of 140 trades were already nonpositive after spread/slippage and before fees**. The deterministic agent's aggregate gross is negative. The issue therefore includes entry/exit selection and execution friction, not merely an accounting charge that should be removed.

Gross above already includes spread and modeled slippage. The separately reconstructed $5.09 slippage cost is a component of gross, not an additional amount to subtract again. Funding is too small in this sample to explain the loss.

### 3. AI has narrow controls and incomplete outcome context

The AI schema only permits three weights and an entry threshold. It cannot change the indicator definitions, entry/exit horizon, reversal logic, profit management or contract-selection model. BTC and ETH already use `gpt-6.2-sol`; SOL still uses `gpt-6-luna`. The current process reports no API errors. There is no evidence that simply selecting a larger model fixes this design.

Each asset's threshold has risen to the allowed maximum **0.65** over twenty policy publications. Repeatedly increasing selectivity is not evidence of a learned profitable decision rule. The nine closed trades entered at .65 produced one win and about +$0.057 net; that small, dependent, later-period subset cannot establish an edge or a better threshold. Earlier/later threshold cohorts face different market conditions.

`n_agent_context()` includes recent **exit events**, cumulative statistics, current market features and the latest policy. Exit memory omits paired entry price/time, holding duration, entry feature values, maximum favorable/adverse excursion and the complete entry policy. The AI cannot reliably diagnose whether trades entered late, exited prematurely, or never had enough favorable movement.

### 4. AI policy publications can change an open trade's exit rule

Fifteen of 42 completed AI trades were open during at least one new policy publication. `n_publish()` immediately replaces the asset policy, and `manage()` evaluates reversals with that current policy. The position does not retain its entry weights. Therefore a position may enter under one signal definition and be managed under another.

The log records threshold publications, but not their full weights/rationale/revision associated with each trade. It cannot establish which of those publications materially changed an exit. Freeze a trade's strategy configuration and identify it in the ledger so outcomes can be attributed correctly; protective risk exits remain independent.

## SPY/QQQ currently share crypto's feature family

`signal()` in `nova/src/engine.c` calculates the same three components for every asset:

1. `tanh(impulse)` from fast/slow price means;
2. `tanh(0.7 × pressure + 0.6 × flow)`;
3. normalized price-stretch reversion damped by trend strength.

| Market | Fast / slow means | Deterministic trend / pressure / reversion |
|---|---|---|
| Crypto | 10 / 60 seconds | Asset-specific weights |
| SPY | 10 / 90 seconds | .35 / .30 / .35 |
| QQQ | 4 / 60 seconds | .65 / .25 / .10 |

SPY/QQQ have different call/put mapping, sessions, contract sizing, premium stops and targets from futures. Their prices are independent. But there is no actual VWAP-reclaim detector for SPY or breakout/retest state machine for QQQ; the descriptive policy names currently overstate that distinction.

Missing from options decisions: session VWAP and real session phase, opening/prior ranges, sustained acceptance/rejection of price levels, volatility compression/expansion, option premium response, IV/Greeks, theta relative to holding time, and a contract-specific net-movement estimate. Contract selection mainly considers eligibility, affordability, strike proximity and relative spread. SPY and QQQ share the same 15% premium stop, 25% target and 20-minute holding limit.

The options AI input also receives only the underlying's market snapshot, not the candidate contract quotes, expiration, Greeks or premium-response history. Reweighting crypto-style underlying features cannot compensate for missing option economics.

Basic calculations and the risk/execution infrastructure can be shared. The **setup definitions, contract economics and decision policies** should be distinct and evaluated independently.

## Concrete redesign to evaluate

These are testable proposals, not measured improvements or claims of novel, proven alpha.

| Specialist | Proposed own features | Proposed decision behavior |
|---|---|---|
| Kraken perpetuals | Fixed-time price variation; persistent exchange taker flow; price response to that flow; continuation versus exhaustion; movement relative to fees/spread/funding | Separate continuation and failed-move setups; confirm actual structural invalidation before a reversal exit; evaluate achievable movement over the same horizon used for exits. |
| SPY options | Session-value reclaim after a measurable VWAP excursion; sustained acceptance of the reclaimed level; rejection/recapture of opening or prior ranges | Buy a call on a qualified upward reclaim or a put on a qualified downward failure. Invalidate the underlying setup when its level fails; assess the selected contract's premium costs and time decay separately. Test trend sessions separately rather than assuming SPY always mean-reverts. |
| QQQ options | Volatility compression followed by directional range expansion; path efficiency; breakout persistence; retracement depth and recovery on a pullback | Separate breakout continuation and pullback-resumption setups; avoid treating an already extended move as a fresh breakout. Use QQQ-specific horizon/invalidation rules and contract economics. Test range sessions separately rather than assuming QQQ always trends. |

For both option specialists, assess a selected contract's sensitivity to the underlying move, IV changes and elapsed time. A local scenario approximation is `Δpremium ≈ delta × Δunderlying + 0.5 × gamma × Δunderlying² + vega × ΔIV + theta × Δtime`, with explicit units and model assumptions. Subtract the actual quoted spread, modeled slippage and fees before calling the scenario attractive. This approximation is not a forecast or guaranteed price, and short-dated American-style ETF options need appropriate model limitations. Do not fabricate missing Greeks or future IV.

Alpaca's selected free **indicative** option quotes are modified and option trades delayed. They can support software/paper experiments, but not a claimed executable option-flow edge. IEX underlying volume is single-venue activity; any VWAP/volume feature needs that provenance and cannot be labeled consolidated market volume. The current clock helper sets `market_open_ms` to `now − 1` while open, which suffices for its boolean session gate but cannot anchor a true session VWAP/opening range. Use the actual session-open timestamp for those features.

Sources: [OIC: volatility and Greeks](https://www.optionseducation.org/advancedconcepts/volatility-the-greeks), [Alpaca: option chain and indicative feed limitations](https://docs.alpaca.markets/us/reference/optionchain), [Alpaca: IEX versus consolidated market data](https://alpaca.markets/learn/connect-alpaca-trading-mcp-server-to-ai-clients).

## Improvement order and acceptance criteria

1. **Make decisions attributable.** Freeze the entry policy; record its version and full parameters, entry/exit features, costs, holding time and favorable/adverse excursion. Add bounded asynchronous market-data capture and complete AI review history, preserving the allocation-free C decision path.
2. **Correct the entry/exit horizon mismatch.** Evaluate persistent, structure-based reversal exits and cost-aware profit management together with entry selection. Keep protective stops. Do not assert that a longer hold or a smaller profit target improves returns from this fill-only sample.
3. **Implement separate SPY and QQQ setup modules and corresponding AI contexts.** Reuse low-level C infrastructure, but give each specialist its own feature definitions, setup state, contract-selection criteria and exit policy. Keep Kraken futures routing unchanged.
4. **Compare frozen versions prospectively.** Use later, unseen recorded sessions and small paper allocations. Track net expectancy, profit factor, drawdown, turnover, holding times and opportunity/skip counts alongside win rate. Keep independent market/time segments and avoid tuning to this one short sample.

Avoid a return to a stack of mandatory confirmations or a requirement to first accumulate winning trades: allow bounded paper exploration with visible reasons and preserve the hard freshness/liquidity/capital/risk protections. A low sample count means uncertainty. It does not justify either forced trades or permanently disabling every candidate.

With the observed payoff sizes held fixed, break-even win rates would be roughly 31% for either agent, versus the observed 9%/14%. This is arithmetic on the existing sample, not a target that can be imposed on a future strategy. An improvement must raise net expectancy without hiding losses, extending risk indefinitely, removing realistic costs or reducing activity to almost zero.

No raw NOVA quote trajectories are currently recorded. Consequently, the available fill ledger cannot reconstruct MFE/MAE, missed opportunities or alternate exits. A claimed new backtested win rate from this dataset alone would be unsupported. The present audit establishes what is failing and what must be measured to validate a fix; it does not establish improved future profitability.
