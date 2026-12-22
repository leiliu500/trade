# QQQ options — expansion/pullback specialist v3

Independent QQQ-only feature pipeline sampled at most once per elapsed second:
1. Range expansion: signed breakout distance beyond the preceding observed 60-second range, normalized by price-path noise.
2. Directional efficiency: signed net displacement divided by total traveled price distance, discounted when the observed range is small.
3. Pullback resumption: recent movement in the broader path direction, discounted by depth below the prior high or above the prior low.
Baseline weights 0.45/0.35/0.20, threshold 0.25. These are alternatives that contribute to one score, not three mandatory confirmations. No SPY anchor/reclaim formula and no crypto pressure formula. Do not assume QQQ always trends. Gaps are not interpolated into synthetic observations.

Entry rule `QQQ sustained entry v3.1` applies to BOTH agents. Require at least twenty sampled observations spanning twenty seconds within the last minute; gaps over five seconds restart that evidence window, and the last sampled feature must be at most two seconds old. Direction-adjusted efficiency feature must reach 0.20. The move must already have exceeded the larger of observed noise (two-bp minimum) and underlying spread at least five seconds earlier. Reject a current retracement greater than one noise unit. These are experimental fixed entry defaults, not optimized profitability estimates. At the next-quote fill, recheck this evidence and the frozen policy's full threshold, not just its sign. Entry events retain the rule label and actual fill-time score/features; intent events retain the earlier decision evidence. This entry-only revision leaves existing position management intact. Version-3 totals include earlier entry rules: do not attribute all v3 results to this revision.

Calls for positive scores; puts for negative scores. Standard 100-share, one-to-seven-day contracts. Rank moneyness, relative spread and proximity to four days expiry. Whole-contract $500 premium cap including fees. Premium stop 15%; target max(18%, estimated round-trip costs times policy multiple); baseline reversal minimum age 180 seconds and persistence 30 seconds; maximum hold twenty minutes. Protective/session/risk exits override minimum age. New parameters apply only to later entries.

IEX underlying activity is single-venue. Free indicative options are modified and not executable OPRA evidence. Contract Greeks/IV are absent: never invent them or claim a fair-value/volatility edge. These policies require prospective validation after costs.
