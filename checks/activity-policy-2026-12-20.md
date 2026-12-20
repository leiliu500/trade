# Horizon-aware activity and fresh model reviews

Deployed `dual-research-7` as paper run 13 on December 20, 2026. Qualification policy 2 activated at **05:58:19.248 UTC**. The feature/execution context remains version 5 so compatible unfinished training and saved experiment plans survive the deployment.

## Changes

| Holding horizon | Training trades | Trades in each test/review | Active quarters |
| --- | ---: | ---: | ---: |
| 30–180 seconds | 12 | 4 | 4 of 4 |
| 5 minutes | 8 | 3 | 2 of 4 |
| 15 minutes | 4 | 2 | 2 of 4 |

The same policy applies independently to BTC and ETH and to both research engines. Profit after costs, the training drawdown deduction, comparison with the baseline, the extra profit allowance, execution stress and account risk limits remain required. Zero-trade evidence fails.

The initial two validation blocks must use quotes later than the policy's durable activation timestamp. Restarting does not move this timestamp. Prior policy results remain auditable and cannot become new approvals through relaxed retrospective validation.

Approved models receive numerical reviews on each next 7,200 fresh samples, approximately two hours. Coefficients stay frozen. Passing reviews advance the evidence timestamp while retaining the latest two disjoint validation blocks. Failed reviews revoke entry eligibility; missing data cannot extend the three-hour evidence lifetime. Reviews require no OpenAI calls. Active-model state and successful/failed reviews are committed together and recover across restarts. A failed challenger does not replace a still-valid incumbent. Reviews of the same model can stop entries while a position is open; existing position exit settings are unchanged.

## Verification

- `make all check verify-db` built successfully; model regression tests passed.
- AddressSanitizer and UndefinedBehaviorSanitizer regression run passed.
- PostgreSQL tests passed using only session-local temporary tables. Covered activation-time persistence, post-policy validation boundaries across restart, model recovery, no expiry reset, successful and failed reviews, duplicate/older writes, engine disablement, context isolation and zero API calls during recovery.
- Browser checks passed against the deployed service, including dynamic activity requirements, both research dashboards, candidate audits, access controls and phone layout. Chromium required execution outside the process sandbox.
- Docker service and database were healthy after deployment. All four engine/asset research streams restored saved checkpoints without repeat API calls.

## Trading evidence

The [post-deployment snapshot](activity-policy-2026-12-20.json) records actual state. Both automated benchmark accounts still had **zero fills**, and no approved model existed in `active_research_models`. This deployment removes unnecessary activity restrictions and fixes model continuity; it does not establish profitability or prove the zero-trade objective has been achieved. The deterministic ETH training preview had three 15-minute trades and +$3.52, below the new minimum of four. The LLM ETH preview met the new activity requirement with four trades and +$0.21, but failed the profit-after-drawdown requirement. Both BTC previews had no trades. Training previews are not unseen validation and do not authorize entries.
