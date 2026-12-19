# Trading audit — December 19, 2026

The read-only PostgreSQL audit inspected run 4, which started at 08:08:33 UTC,
and its journal, observations, research frames and research trials. The service
was online, both markets were ready, the account was not halted, and fills,
closed trades and P&L were all zero. Earlier run 2 did trade both contracts;
zero fills describes the current run, not all database history.

| Finding | BTC / PF_XBTUSD | ETH / PF_ETHUSD |
|---|---:|---:|
| Completed research batches | 3 | 3 |
| Approved / adopted models | 0 | 0 |
| Selected candidate's training trades in each completed batch | 0 | 0 |
| Queued entries | 2 | 4 |
| Cancelled entries | 2 | 4 |
| Actual entry fills | 0 | 0 |
| Completed positive-projection 30-second diagnostics | 10 | 18 |
| Profitable diagnostics in that group | 0 | 2 |
| Mean diagnostic return, net basis points | -13.82 | -12.62 |

The three completed reviews ended at 10:11:39, 12:14:42 and 14:16:47 UTC.
All six results say `Insufficient training evidence`. They never reached the
unseen validation blocks. There are six matching `Model rejected` journal events
and no `Model adopted` events. This is a failed qualification, not a failed
database publication. Preview records are not completed trials or promoted models.

The active strategy is the baseline for both assets. Six signals are displayed;
the learner uses nine normalized inputs. Definitions and eligibility rules are
shared, but market windows, observations, candidate coefficients, trial results,
position state and decisions are independent. The peer-gap input reads the other
asset; collateral and account risk limits are shared.

All six queued entries lost confirmation within 0–67 ms, before the configured
120 ms minimum latency. ETH cancellations cite costs or disagreeing depth; BTC
cancellations cite the range-to-cost buffer. Later qualifying setups also failed
the recent-outcomes gate. Among sampled base-setup rejections, insufficient range
dominates. In retained run-4 frames inspected around 15:29 UTC, mean estimated
round-trip cost was 13.23 bp for BTC and 14.95 bp for ETH, versus mean minute ranges
of 6.06 and 7.26 bp. Observation and rejection samples are not uniform time samples.
Diagnostics are hypothetical quote checks, not account fills or independent trades.

The requested policy is to retain profitability gates and fix defects only.
No threshold, fee, delay, model promotion criterion or strategy rule was relaxed.
The reporting changes add per-asset decision and execution counters to the API
and dashboard and replace generic cancellation messages with the actual gate.
`markets[].trades` continues to mean incoming exchange trades, not account fills.

Reproduce the database audit with:

```sh
docker-compose exec -T ledger psql -U meridian -d meridian -P pager=off -v audit_run=4 < checks/trading-audit.sql
```

The C regression suite and address/undefined-behavior sanitizers passed. The
recorded public-market replay from 07:48 UTC also completed a BTC round trip
with unchanged gates; this verifies execution, not profitability. The paper
simulator has no exchange order API.
