# Deterministic specialists — strategy v3

C operates on bounded in-memory state with no allocation or database/network calls on the quote path. Each root has independent one-second sampled path state. Kraken features are cost-scaled displacement, path persistence and actual taker-flow response. SPY uses anchor acceptance/reclaim/range rejection; QQQ uses range expansion/efficiency/pullback resumption. Each combines three features with its own fixed weights; missing flow does not block otherwise qualifying movement.

Freeze policy and exit parameters at entry. Crypto profit targets adapt to observed costs and price variation; stops remain capped at 100 bps. Reversal requires minimum age plus persistent adverse score, and data gaps restart confirmation. Protect gains only after net favorable movement exceeds costs. Maintain hard funding, freshness, liquidity, session, cash, drawdown and maximum-hold controls. No forced trades, historical-win prerequisite, profit promises or live order submission.

Record strategy version, paired entry/exit details and measured excursions. Keep lifetime losses and separately report strategy-v3 results. PostgreSQL persists bounded sampled quotes asynchronously; those records are not a tick-complete replay feed.
