# Zero-trade audit — 2026-12-20

Snapshot: run 9, 2026-12-20 01:31:11.633 UTC. Sources: `/api/state`, reference `journal`, and `coordinator_trials`. This is a historical observation, not a current-state assertion.

The feed was online and both markets ready. The reference and both research accounts had zero fills.

| Account / asset | Evidence | Result |
|---|---|---|
| Reference BTC | 8 queued, 8 cancelled | Depth disagreement: 5; range below costs: 2; spread: 1 |
| Reference ETH | 9 queued, 9 cancelled | Depth disagreement: 3; predicted move below costs: 3; spread: 3 |
| Deterministic BTC | First full training batch: 0 closed trades | Insufficient training evidence; no promotion |
| Deterministic ETH | First full training batch: 0 closed trades | Insufficient training evidence; no promotion |
| LLM BTC | First full training batch: 0 closed trades | Insufficient training evidence; no promotion |
| LLM ETH | First full training winner: 17 closed trades, net −$15.5178967223 | Failed training profit; no promotion |

All 17 reference orders lost confirmation before filling. Cancellation ages ranged from 0 to 176 ms; some exceeded the 120 ms minimum delay but had not filled on eligible later depth. This does not establish an execution defect. BTC's recent one-lot probe mean was −12.6753 bp across 253 completed observations; ETH's was −13.7055 bp across 229. Both baseline entry streams were paused by their negative-outcome gate.

The completed research batch covered 2026-12-19 16:00:14.388 through 2026-12-20 00:05:04.121 UTC. All four engine/asset results were unapproved and ran zero validation folds because training qualification failed. BTC and ETH had distinct candidate choices, fits and decisions. A subsequent 3,600-frame preview had an ETH winner with one closed trade and +$2.03855; a short training preview cannot qualify for runtime promotion.

At the snapshot, estimated round-trip costs were about 13.18 bp for BTC and 15.36 bp for ETH, versus one-minute ranges of 4.48 bp and 3.84 bp. These observations explain why merely removing cost gates would not demonstrate profitable trading.

The manual account provides operator-directed paper execution separately. Its trades, fees and P&L must not count toward research activity, validation, or model promotion. Automated profitability gates remain unchanged.
