# SPY deterministic paper trading review, December 24, 2026

## What happened

NOVA recorded ten deterministic SPY closes from December 22 through 16:58:53 UTC on December 24 (event watermark 3673). Entry and exit prices, quantities and both fees reconcile with the dashboard. Six winners earned $63.18 and four losses cost $170.99, for **−$107.81 net**. Three protective stops alone cost $169.67. The seven exits requested by gain protection realized $61.86 in total, including one loss after the delayed fill.

At entry 3641, SPY was above its anchor but falling. The old acceptance indicator multiplied signed anchor distance by **absolute** path efficiency. Acceptance alone contributed +0.2606 to the call score, exceeding the 0.25 threshold. The option never showed a net gain and lost $50.55. The directional rule removes that contribution. Reclaim signals can still qualify during a reversal if the price holds the reclaimed side and its five-second move agrees.

## Initial directional rule checks

Across 48,102 sampled SPY observations during the entry window through market sample 1470566, 83 cleared the old score threshold. The revised score and path checks retained 57 observations, comprising 32 calls and 25 puts. This diagnostic used the captured feature vector, the sign of nonzero anchor acceptance to identify the side of the anchor, and the sampled midpoint path to reconstruct direction. All 83 qualifying observations had a known anchor side. Consecutive observations can represent the same opportunity. This count excludes contract selection, allocation, cooldown and fill checks.

The following exercise holds the original entries and quantities fixed and isolates the new exit. After one 60-second signal window, the agent can exit a losing trade that never armed gain protection. The trigger requires a net loss at least as large as the estimated round-trip cost. For each trigger, the calculation used the first subsequent sampled bid at least 100 ms later with enough displayed size, two basis points of adverse exit slippage and the recorded fees.

| Original entry | Actual stop net | Sampled exit age | Estimated exit net |
|---|---:|---:|---:|
| 1475, Dec 22 put | −$60.58 | 61.87 s | −$34.59 |
| 2934, Dec 23 put | −$58.54 | 72.25 s | −$6.55 |
| 3641, Dec 24 call | −$50.55 | 61.55 s | −$20.56 |

The other seven positions closed before 60 seconds. The revised entry rule could prevent some of these trades, so the entry and exit effects cannot be added together. Earlier exits can also cut off recoveries. These in-sample diagnostics use sampled indicative quotes and omit intervening ticks, new trades and changes in allocation. They cannot establish profitability. Evaluate the new rule prospectively using net per close, average win and loss, stop frequency, drawdown and the number of trades.

## Trend and reclaim v3.2

The final version keeps the directional score and adds three indicators for entry and exit decisions. A signed 20-second linear regression fit, five-second movement relative to noise and position within the 20-second range must agree to identify an adverse trend. A reclaim must also cover the SPY spread. If a position has lost at least its modeled round-trip cost and the trend turns against it, the engine can request an exit after 20 seconds. The existing protective stop and delayed bid fill still apply.

The table uses the same 537,661 SPY stock and option samples through sequence 1470566 for each variant. The initial period informed the changes. The original rule refers to commit `599e3db`. The directional draft is the first revision above. A candidate that boosted acceptance with the square root of the product of acceptance and trend fit lost $20.60 across 16 closes. That candidate was discarded.

| Sampled simulation | Wins / closes | Net after modeled costs |
|---|---:|---:|
| Original deterministic rule | 17 / 22 | −$46.65 |
| First directional draft | 8 / 14 | +$5.89 |
| Trend and reclaim v3.2 | 8 / 13 | +$12.41 |

December 22 contributed −$12.49 to the final simulation versus +$22.12 originally. December 23 contributed +$22.68 versus −$35.86, and the partial December 24 session contributed +$2.22 versus −$32.90. There were no open positions at the end of these samples.

**Subsequent check.** On the next 14,935 samples through sequence 1504096 (approximately 16:59–17:30 UTC on December 24), both drafts stayed flat. The original rule gained $8.89 on two trades. The test included the preceding two minutes for warmup. These results are too limited to establish an improvement. The live paper ledger also added two wins, taking the original deterministic agent to eight wins in twelve closes and −$98.92 net.

### Reproduce the sampled comparison

Build with `make -f nova/Makefile build/audit-nova-spy`. Export one UTC day of ordered `nova_market_samples.payload` records where the symbol starts with SPY, including the option contracts. Supply the session open and close as Unix milliseconds, including the December 24 early close.

```sh
build/audit-nova-spy 1797949800000 1797973200000 < dec22.jsonl
build/audit-nova-spy 1798036200000 1798059600000 < dec23.jsonl
build/audit-nova-spy 1798122600000 1798135200000 < dec24.jsonl
```

For the original control, link the same audit source against the core files and header from `599e3db`. The standalone audit uses GNU linker wrapping to restore recorded feature values. The sign of the original acceptance value supplies the anchor side. A zero value leaves the side unknown. The audit cannot reconstruct absolute VWAP and is unsuitable for policies that depend on the magnitude of anchor distance outside the recorded features.

Each simulated day starts flat on the default account with the 10% daily paper limit. Contracts enter the candidate list as quotes arrive and remain subject to freshness checks. The stream omits intervening ticks, trade prints and catalog removals. Filters, fills and re-entry timing can differ from the running account, which also shares allocation with AI and portfolio risk across markets. The comparison cannot be substituted for actual ledger results.

## Verification

The C build, core and MessagePack tests, address and undefined behavior sanitizer checks and PostgreSQL recovery tests passed. A separate restoration from a copy of the v5 paper ledger recovered all ten deterministic closes under Earlier with zero unmatched closes, zero new-rule closes and all four prior AI closes. A second isolated restore with the final code retained all twelve closes, all four AI closes and no unmatched deterministic closes. Desktop and mobile browser tests passed against a local fixture. The production paper service remained unchanged during testing.

## Deployment

The NOVA paper service restarted with SPY v3.2 at 17:33:54 UTC on December 24, 2026. PostgreSQL continued running. The deployed image ID begins with `59903a17ee1c`. The previous image is tagged `flux-system:before-spy32-20261224`. The local backup `data/nova-before-spy32-20261224.dump` covers the checkpoint and event ledger.

Docker reported both services healthy and the health endpoint returned HTTP 200. All three feeds connected. The dashboard displayed live SPY path indicators and passed desktop and mobile browser tests. Cash, the open BTC paper position, daily 10% risk limit, renewal deadline and agent counters reconciled across the restart. All 12 prior deterministic SPY closes remained under Earlier with net −$98.92. No trades had closed under the new rule at verification. The v5 checkpoint persisted and the sample count advanced. AI policy reviews returned HTTP 429 before and after deployment. Deterministic decisions continued.
