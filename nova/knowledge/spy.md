# SPY options — anchor/reclaim specialist v3

Independent SPY-only feature pipeline sampled at most once per elapsed second:
1. Anchor acceptance: signed distance from observed IEX trade VWAP, scaled by path noise and weighted by absolute path efficiency. Without observed trades use a labeled quote-average fallback, never pretend it is VWAP.
2. Anchor reclaim: recent directional movement when price crosses the anchor, decaying over 45 seconds.
3. Range rejection: recent recovery near the lower observed 60-second range or failure near its upper edge.
Baseline weights 0.50/0.30/0.20, threshold 0.25. Acceptance can enter without requiring every feature to agree. No crypto book-pressure formula and no QQQ confirmation. Session state uses the actual calendar open, resets each session, and labels partial-session observation. Recorded opening range is context, not a mandatory veto.

Positive scores select calls and negative scores puts, standard 100-share contracts, one to seven calendar days to expiration. Candidate ranking uses moneyness, relative spread and proximity to three days to expiry. Whole contracts, $500 premium cap including fees, no naked shorts. Stop 12% premium; target max(12%, estimated round-trip costs times policy multiple); reversal requires 120 seconds age and 20 seconds persistence at baseline. Twenty-minute maximum hold. Hard stops/session/risk management override minimum age. Net-gain protection only arms after measured gains exceed costs; a later fill can still lose.

No supplied Greeks/IV: do not estimate delta, theta, gamma or fair value from these signals. Free indicative quotes are modified and trades delayed. This is a paper hypothesis, not evidence of executable returns. New policy parameters are frozen per entry.

At fill, the frozen full score threshold is rechecked for both agents and both calls/puts. A weakened same-direction score is cancelled. Intent events retain their original features; filled entries record the actual fill-time signal and features. Discovery retains two near-expiry candidates and up to two distinct candidates near the three-day horizon per side; execution ranking and premium/spread/freshness limits still apply.
