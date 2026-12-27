# BTC, ETH and SOL paper review, December 24, 2026

**The v3.2 candidate reduced turnover and total losses. Average loss per close increased.** The results support further paper evaluation only. All six agents use the [same new entry and gain protection checks](../nova/README.md) with separate contract histories and their own score weights. No portfolio limits, feeds or option decisions changed.

## Adaptive entry comparison, v3.3

**No asset had a zero-entry day in the three windows.** Both v3.2 and v3.3 had at least one fill in all nine asset-day combinations. The first and last windows are partial days. These observations cannot rule out future quiet days. Counts below are deterministic fills. AI policies still need to be valid for AI entries.

| UTC window | BTC entries | ETH entries | SOL entries | v3.2 marked | v3.3 marked |
|---|---:|---:|---:|---:|---:|
| Dec 22 | 8 | 8 | 7 | −$3.64 | −$3.84 |
| Dec 23 | 4 | 10 | 11 | −$0.71 | −$0.42 |
| Dec 24 through 21:18 UTC | 10 | 14 | 6 | −$4.48 | −$4.40 |
| Total | 22 | 32 | 24 | −$8.83 | −$8.66 |

V3.3 filled 78 entries, including 72 pullback recoveries, three momentum continuations and three range reversals. All 78 closed and 40 won. V3.2 won 35 of 72. The $0.17 net difference is small. The new rules increased SOL's combined loss by $0.17. The sample cannot establish an edge for any setup.

The initial draft added 29 momentum trades on December 22–23 and lost $6.16 on those entries. Several confirmation rules were compared on those dates. The selected rule requires the price 15 seconds ago to have already broken the earlier range, limits the latest acceleration and requires efficient movement with aligned taker flow. December 24 performance was already known for the baseline. Under three bps slippage per side, v3.3 lost $9.29 on 59 closes against $10.17 on 57 closes for v3.2. On the separate 10,202-sample follow-up both versions closed three trades for a $0.65 loss.

Run the commands below and compare `adaptive` with `resumption`. Each asset reports filled `entries` including any still open at the cutoff. The adaptive row also breaks down entries by setup. Both AI and deterministic paths were tested for each direction, low volatility, mode changes at fill, and failure to meet the original frozen threshold. The fixed-policy AI figures below describe the earlier v3.2 experiment only.

## Actual v3.1 ledger

Through event 3849 at 21:18:38 UTC, the reconciled v3.1 deterministic results were as follows.

| Contract | Wins / closes | Net | Protective stops |
|---|---:|---:|---:|
| BTC | 29 / 55 | −$1.44 | 25 |
| ETH | 29 / 61 | −$5.36 | 31 |
| SOL | 21 / 57 | −$8.39 | 33 |
| Total | 79 / 173 | −$15.18 | 89 |

The fills earned $0.54 before fees and funding, including spread and modeled slippage. Fees and estimated funding consumed $15.73. There were zero v3.1 AI closes. All three AI policies had expired and the service reported an HTTP 429 review failure. New AI entries still require a valid policy.

## Deterministic replay for v3.1 and v3.2

The two cases used the same 435,906 sampled books. Each UTC day started flat with fresh history. Marked results include modeled liquidation of remaining positions at the last quote. The first day begins at the start of the archive. The last ends at sample 1572054.

| UTC window | v3.1 wins / closes | v3.1 marked | v3.2 wins / closes | v3.2 marked |
|---|---:|---:|---:|---:|
| Dec 22 | 56 / 111 | −$8.75 | 9 / 21 | −$3.64 |
| Dec 23 | 48 / 93 | −$7.12 | 14 / 22 | −$0.71 |
| Dec 24 through 21:18 UTC | 41 / 95 | −$10.11 | 12 / 29 | −$4.48 |
| Total | 145 / 299 | −$25.98 | 35 / 72 | −$8.83 |

| Closed P&L by contract | v3.1 | v3.2 |
|---|---:|---:|
| BTC | −$7.84 | −$0.83 |
| ETH | −$9.27 | −$4.13 |
| SOL | −$8.75 | −$3.88 |

Average net per close fell from −$0.086 to −$0.123. Win rates were 48.5% and 48.6%. Maximum observed daily drawdown fell from 0.123% to 0.049% of the simulated account. Raising slippage from 2 to 3 bps per side produced marked totals of −$28.61 and −$10.17 across 242 and 57 closes respectively. Slippage enters the signals and changes which trades qualify.

The December 22–23 comparison informed the choice of entry rules. A weaker recovery filter lost $11.38 on December 22 alone. Other tests included deeper pullbacks, breakouts, tight ranges, flow confirmation and different gain protection. December 24 quotes were reserved for a later check, although the aggregate paper results were known. On that day ETH worsened from −$1.91 to −$2.74 closed. An exploratory wider target tested afterwards increased the three-day loss to $9.14 and was discarded.

On the next 10,202 samples through 22:48 UTC (sequence 1582256), both versions restarted flat. V3.1 closed nine trades for −$0.32 and ended with two open, for −$0.74 marked. V3.2 closed three for −$0.65 with none open. This short check gives little evidence about future performance.

## AI decision checks

Tests exercised long and short intent, delayed fill, cancellation, gain protection and earlier-rule positions for both owners on each contract. A separate local simulation enabled a fixed second agent alongside the deterministic agent with the last observed weights and thresholds held constant for each window. BTC used .55/.30/.15 at .32, ETH used .45/.40/.15 at .45 and SOL used .45/.45/.10 at .50. The target multiple was 2.5. The fixed agent closed 113 trades for −$8.84 under v3.1 and 35 for −$2.55 under v3.2. Agent priority rotates and the two owners share one slot. These synthetic policies exercise the execution path. They provide no estimate of adaptive model performance.

## Reproducing the deterministic comparisons

Use the CSV columns described in the [prior review](crypto-trading-2026-12-23.md), ordered by sequence for the three Kraken perpetual contracts only. The first file ends at 1572054. The second starts at 1572055 and ends at 1582256. The `selective`, `resumption` and `adaptive` rows correspond to v3.1, v3.2 and v3.3 respectively.

```sh
make -f nova/Makefile build/audit-nova-crypto
for start in 1797897600000 1797984000000 1798070400000; do
  for slip in 2 3; do
    build/audit-nova-crypto quotes.csv "$start" "$((start+86400000))" "$slip"
  done
done
build/audit-nova-crypto forward.csv 1798147118454 1798152482085 2
```

The replay uses $10,000 starting capital, a 10% daily drawdown setting, up to $100 per position, 5 bps taker fees per side, estimated funding of 1 bp per hour, recorded flow and next-quote fills. Reconstructed score inputs matched 434,301 of 435,906 samples within 0.000001 at default costs. The archive omits intervening ticks and some connection changes. The replay excludes live policy generation, options and shared portfolio interventions. No version was profitable in aggregate.
