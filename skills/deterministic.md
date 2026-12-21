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

## Cost and price confirmation indicators

The optional, versioned `deterministic_cost_gate` activates three custom
indicators. All inputs are available at the decision tick; none use future
prices. These are uncalibrated entry filters, not expected-return estimates.

1. **Cost coverage** = directional observed movement / (modeled round-trip cost
   + 2 basis points). Pulse uses signed fast-minus-slow average separation.
   Recoil uses the distance back toward the slow anchor. Costs use executable
   bid/ask, adverse slippage, tick rounding, both fees and a conservative funding
   debit over the maximum hold. Funding credits do not lower the hurdle.
2. **Price confirmation** = side × (midpoint − fast average) / midpoint × 10,000.
   Positive values support continuation for Pulse and recovery toward the anchor
   for Recoil. A stretched price alone is insufficient to fade a trend.
3. **Book support** = side × top-of-book pressure. Values below −0.35 identify
   strong opposing displayed pressure. Book quantities can be transient; this
   indicator cannot independently justify a trade.

Enter only when cost coverage ≥ 1, price confirmation > 0 and book support ≥ −0.35.
The checks run after agent ownership selection. Rejected deterministic proposals
remain rejected instead of silently becoming AI-owned fills. Exploration has no
evidenced movement target and cannot pass this filter. Genuine AI-owned entries
retain their separate behavior. Existing protective exits always remain active.

The audit stores every indicator and the first failed check: cost coverage,
price confirmation, opposing book pressure, or exploration. The dashboard shows
the raw proposal even while a position or cooldown prevents another entry.

Legacy policies default the filter off for reproducibility. Enable it through a
versioned paper trial. Low activity, zero trades, lower position size, or a lower
dollar loss alone do not establish profitable alpha. Retention also requires
at least twenty deterministic trades, positive net results and an uncertainty
buffer, alongside the existing overall trial criteria.
