# QQQ options — expansion/pullback specialist v3

Independent QQQ-only feature pipeline sampled at most once per elapsed second:
1. Range expansion: signed breakout distance beyond the preceding observed 60-second range, normalized by price-path noise.
2. Directional efficiency: signed net displacement divided by total traveled price distance, discounted when the observed range is small.
3. Pullback resumption: recent movement in the broader path direction, discounted by depth below the prior high or above the prior low.
Baseline weights 0.45/0.35/0.20, threshold 0.25. These are alternatives that contribute to one score, not three mandatory confirmations. No SPY anchor/reclaim formula and no crypto pressure formula. Do not assume QQQ always trends. Gaps are not interpolated into synthetic observations.

Calls for positive scores; puts for negative scores. Standard 100-share, one-to-seven-day contracts. Rank moneyness, relative spread and proximity to four days expiry. Whole-contract $500 premium cap including fees. Premium stop 15%; target max(18%, estimated round-trip costs times policy multiple); baseline reversal minimum age 180 seconds and persistence 30 seconds; maximum hold twenty minutes. Protective/session/risk exits override minimum age. New parameters apply only to later entries.

IEX underlying activity is single-venue. Free indicative options are modified and not executable OPRA evidence. Contract Greeks/IV are absent: never invent them or claim a fair-value/volatility edge. These policies require prospective validation after costs.
