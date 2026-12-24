# QQQ deterministic paper trading review, December 24, 2026

## Recorded paper trades

Through event 3735 at 17:39:43 UTC on December 24, the deterministic v3.1 agent won 96 of 115 closed trades but lost $27.69 after modeled costs. Its 12 protective stops cost $603.66. Eight occurred on December 24, when the agent won 17 of 27 trades and lost $285.70. These figures exclude earlier entry rules. The AI agent traded a different sample and kept its existing rule.

## Changes tested

[QQQ trend and breakout v3.2](../nova/README.md) filters both calls and puts by multi-window trend, acceleration, breakout quality and each option's premium range relative to costs. It reduces size for marginal coverage or high volatility. A weak premium alone cannot trigger the new loss exit. An adverse move in QQQ must confirm it. The agent can also tighten gain protection when momentum fades.

## Matched sampled simulations

The two runs used identical inputs and the default 100 ms minimum delay. Each started flat every session and finished with no positions or pending orders.

| Session | v3.1 wins / closes | v3.1 net | v3.2 wins / closes | v3.2 net |
|---|---:|---:|---:|---:|
| Dec 22 | 48 / 57 | −$158.49 | 26 / 40 | −$57.07 |
| Dec 23 | 57 / 65 | +$184.98 | 31 / 40 | +$99.77 |
| Dec 24 through 17:46:48 UTC | 16 / 27 | −$308.26 | 13 / 18 | +$53.57 |
| **Total** | **121 / 149** | **−$281.77** | **70 / 98** | **+$96.27** |

The win rate fell from 81.2% to 71.4%. Profit factor rose from 0.73 to 1.20. Calls moved from −$22.25 to +$27.78 and puts from −$259.52 to +$68.49. Protective stops fell from 20 (−$1,018.46) to three (−$153.97). Another 13 v3.2 trades exited on momentum reversals for −$305.02. Only one entry was a pullback recovery and it lost $29.31. The sample gives little evidence for that setup.

## Execution delay

The delay is the minimum wait for the next eligible quote on both entry and exit. Changing it changes which trades qualify. The original v3.1 paper ledger had median waits of 595 ms on entry and 1,012 ms on exit. The default v3.2 replay had medians of 633.5 ms and 1,019.5 ms.

| Minimum wait | v3.1 closes | v3.1 net | v3.2 closes | v3.2 net |
|---|---:|---:|---:|---:|
| 100 ms | 149 | −$281.77 | 98 | +$96.27 |
| 500 ms | 128 | −$390.64 | 84 | −$95.47 |
| 1,000 ms | 71 | −$175.91 | 45 | −$155.62 |
| 1,500 ms | 59 | −$354.07 | 38 | −$379.75 |

**The result is sensitive to delay.** The candidate lost money at every increased delay and trailed the baseline at 1,500 ms. These three sessions informed rule selection, including rejection of a faster loss exit. No independent test period was available in this export. Evaluate additional sessions with the rules frozen, tracking realized net, drawdown, stops and fill delays before rollout.

## Reproduction and limitations

Use the ordered JSON payloads from `nova_market_samples` through sequence 1522302 for symbols beginning with QQQ, split by UTC date of `recv_ms`. The three files contain 221,904, 215,906 and 112,179 rows. Supply the following session boundaries in Unix milliseconds.

```sh
make -f nova/Makefile build/audit-nova-qqq-options
for delay in 100 500 1000 1500; do
  build/audit-nova-qqq-options 1797949800000 1797973200000 "$delay" < dec22.jsonl
  build/audit-nova-qqq-options 1798036200000 1798059600000 "$delay" < dec23.jsonl
  build/audit-nova-qqq-options 1798122600000 1798135200000 "$delay" < dec24.jsonl
done
```

For v3.1, compile the same `nova/tools/audit_spy.c` with `-DAUDIT_QQQ` and `-Wl,--wrap=n_features` against the headers and core sources from `c154a4d`. Set `NOVA_AUDIT_EVENTS=1` for event details before each summary. The audit uses archived stock score inputs, reconstructs paths and eligible contracts from observed quotes, and simulates bid/ask fills with displayed size, two bps of adverse slippage per side, $0.10 per contract per side, a $500 budget and a 10% daily drawdown limit.

The archive samples each instrument at most once per second. It omits intermediate ticks, exact catalog changes, shared capital allocation and AI decisions. Replayed fills therefore differ from recorded paper trades. Free indicative option quotes and single-venue underlying prices cannot establish executable profitability.
