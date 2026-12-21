# Independent deterministic agents
Each agent/asset reads only its own market state. BTC emphasizes local impulse, signed volume and persistent liquidity. ETH uses only ETH trend and elastic displacement. SOL emphasizes local flow exhaustion and price response. No cross-asset features are permitted.

Tools: local quote/trade features; bounded policy registry; shared risk allocator; delayed paper broker; per-asset execution calibration; candidate/control discovery and prospective validation; versioned PostgreSQL audit and checkpoint recovery. No SQL, model request, disk write or heap allocation runs inside the decision function.

The portfolio drawdown stop and historical losses must survive migrations and policy changes. Asset exploration allowances renew every 24 hours on a persistent schedule; restart and winning trades must not refill them. Qualification requires positive net execution outcomes in both windows, not schema validity or an arbitrary signal score. Keep independent shadow books active for research without consuming champion capital. Display budget pauses and latest entry timestamps explicitly.
