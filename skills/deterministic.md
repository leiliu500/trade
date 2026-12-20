# Deterministic agent skills

`pulse`, `recoil`, and `explore` are independently configurable compiled skills.
`deterministic=false` disables all three entry skills; exits still run.
The runtime loads their numerical knowledge from `knowledge/policy.json`.

- Pulse: time-weighted fast/slow price separation scaled by observed movement,
  combined with best-bid/best-ask quantity pressure.
- Recoil: fade deviation from the slow anchor when order-book pressure is balanced.
- Explore: after warmup and a quiet interval, propose a quarter-size entry in
  the pulse direction. With no directional evidence, alternate long and short.
  This explicitly values paper activity over selectivity; it is not an alpha claim.
- Memory sizing: a bounded smoothed win-rate multiplier, 0.5–1.25, adjusts the
  skill's next budget based on closed trades after modeled costs.

All proposals pass the same risk/margin/liquidity checks. Stop, target, time,
drawdown, and daily-loss exits run independently of the entry agents.
