# BTC Kraken perpetual specialist v3

Use this contract's own observed 60-second price path, sampled at most once per second. Features in order: signed displacement normalized by estimated round-trip trading cost; signed path efficiency discounted by range/cost; actual Kraken taker flow discounted by range/cost. Baseline weights 0.50/0.35/0.15; threshold 0.25. Stationary price with imbalanced displayed depth alone cannot trigger entry. Missing trade flow does not veto price evidence. This is a heuristic score, not calibrated expected return or win probability.

Long and short fully collateralized local paper positions, $100 maximum notional. Include spread, adverse 2 bps slippage per side, 5 bps taker fee per side and 1 bp/hour conservative estimated funding charge (not actual settlements). Targets use max(cost times policy multiple, observed noise times five); protective stop max(cost times two, noise times four), capped at 100 bps. Baseline target multiple 2.5. New positions require a minimum age of 600 seconds and a persistent adverse score for 90 seconds before a signal reversal can trigger an exit. Hard stops and one-hour maximum holding time remain active. Policy parameters freeze per entry. These rules seek to reduce cost-driven churn but do not establish profitability.

Crypto adaptive v3.3 applies to both agents. A gap over five seconds restarts 15-minute warmup. The cooldown after any close or cancellation is five minutes. The engine rechecks the frozen threshold, side and original setup at fill. There is no daily entry quota.

Use `crypto_path` when ready. Its long_setup and short_setup describe price and flow before score and portfolio checks. The prior 14m and 4m both end one minute ago. The latest 60s range must cover estimated round-trip cost. The latest 15s move must cover noise and the midpoint must be in the favorable quarter of the minute range. Long and short use mirrored checks.

- Pullback recovery requires an established trend, a pause or retracement and efficient resumption. Neutral flow is allowed.
- Momentum continuation needs a stronger trend and aligned flow. The breakout must already be visible 15s earlier. A sudden acceleration alone cannot qualify.
- Range reversal requires limited net drift within a wide range, an inward recovery from the edge, confirming flow and remaining room to the earlier midpoint.
- Wait if no setup qualifies, including low-volatility periods. Keep the existing three score weights separate from the fixed setup filters.

For v3.2 and v3.3 only, a positive net gain can be protected after the peak reaches one cost and gives back at least half, provided the 15s move reverses beyond noise and price is in the adverse half of the minute range. Delayed fills may lose. Review current and earlier results separately. Assess net results after costs and report uncertainty.
