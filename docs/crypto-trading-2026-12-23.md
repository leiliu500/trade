# NOVA crypto paper trading review · December 23, 2026

**Strategy v3 lost $40.62 on 293 closed Kraken perpetual trades.** All six asset and agent combinations lost money. The most promising way to cut losses was to require a larger sustained move before entering, allow more time for a reversal to confirm, and wait longer before re-entering. That combination still lost money in both replay windows. This was an offline evaluation. A subsequent [paper rollout](#paper-rollout) enabled the selective rule for forward measurement.

The [audit results](crypto-trading-2026-12-23.json) cover December 22 at 06:13 UTC through December 23 at 02:00:12 UTC. The audit checked all 2,516 ledger events through the snapshot, paired actual paper fills, recalculated P&L and reconciled each agent's counters. Lifetime crypto including the previous strategy was down $55.64 on 434 closes. The three open positions were marked at a combined −$0.20 and excluded from closed results. Options are excluded throughout.

## Actual v3 trades

| Contract | Deterministic wins / closed | Deterministic net | AI wins / closed | AI net | Combined net |
|---|---:|---:|---:|---:|---:|
| BTC | 15 / 49 | −$7.74 | 19 / 47 | −$5.72 | −$13.46 |
| ETH | 18 / 54 | −$7.93 | 15 / 42 | −$5.34 | −$13.26 |
| SOL | 21 / 64 | −$8.08 | 15 / 37 | −$5.81 | −$13.90 |
| **Total** | **54 / 167** | **−$23.75** | **49 / 126** | **−$16.87** | **−$40.62** |

The win rate was **35.2%**. The average winner earned $0.264 and the average loser cost $0.357. With that payoff mix, breaking even would have required 57.5% wins. That percentage changes when the exit policy changes. Each dollar lost was offset by only $0.40 of gains. The average net result per trade was −$0.139.

The AI agent won more often (38.9% versus 32.3%) but traded less and lost more per losing trade. Both agents lost about 16 basis points per trade on average, measured against entry notional. They shared one position per contract and traded different opportunities. All three crypto AI policies had expired by 01:46:13 UTC, and the process reported seven review errors in eight calls at the snapshot. That limits fresh AI entries and does not explain the full window.

### What consumed the gains

- **Execution costs.** Price changes at the actual simulated fills lost $12.90 before $27.26 of trading fees and $0.46 of estimated funding. The $12.90 already includes $10.90 of modeled slippage. Reversing slippage at the same size and time leaves a $2.00 loss at the quoted sides, even before fees and funding. Six positive trades before fees and funding became non-winners after these charges.
- **Rapid re-entry.** The median delay from one close to the next fill in the same contract was 32 seconds. Of 290 consecutive pairs, 268 reopened within 90 seconds. The 153 quick reversals won 46 times and lost $27.01 net. This describes the subsequent trades. Skipping them would change later opportunities, so $27.01 is not a savings estimate.
- **Entry quality and exits.** Of 190 losses, 115 never showed a positive net mark. Another 75 were profitable at some point before closing at a loss. Stops alone cannot convert the first group into wins, and the best observed mark was never a guaranteed fill. Long trades lost $18.36 on 158 closes. Shorts lost $22.26 on 135 closes. Raising the score threshold alone has little support. Absolute intent scores of 0.50 or higher won 36 of 101 trades and lost $16.33.

| Actual exit reason | Wins / closed | Net |
|---|---:|---:|
| Protective stop | 0 / 119 | −$50.12 |
| Persistent reversal | 1 / 68 | −$16.63 |
| Profit target | 72 / 72 | +$23.79 |
| Protect net gain | 28 / 28 | +$2.81 |
| Maximum holding time | 1 / 3 | −$0.27 |
| Portfolio drawdown stop | 1 / 3 | −$0.19 |

Exit reasons depend on the path after entry. Removing a protective stop does not erase the loss that triggered it. All comparisons kept the existing stop formula and $100 maximum position size.

## Same-quote comparisons

The [offline replay](../nova/tools/audit_crypto.c) feeds the C engine 137,647 time-ordered, sampled Kraken books. The first 96,712 samples guided rule selection. The 40,935 samples from 20:00 UTC onward were evaluated separately with the same rules. Aggregate account results were known before testing. This is one short chronological check and cannot establish repeatability. Each window starts with no positions or prior observations. **Marked P&L** includes the liquidation value of remaining positions at the last available quotes, after modeled costs. Wins count only closed trades.

| Replay rule | Earlier wins / closed | Earlier marked | Later wins / closed | Later win rate | Later marked |
|---|---:|---:|---:|---:|---:|
| v3 deterministic | 48 / 196 | −$32.63 | 61 / 188 | 32.4% | −$34.52 |
| Recheck score at fill | 48 / 190 | −$32.12 | 67 / 184 | 36.4% | −$28.95 |
| One-minute range covers cost | 45 / 152 | −$23.76 | 63 / 181 | 34.8% | −$28.96 |
| Follow 15-minute trend | 32 / 105 | −$13.55 | 64 / 141 | 45.4% | −$14.65 |
| Trade against 15-minute trend | 23 / 87 | −$15.13 | 29 / 109 | 26.6% | −$20.56 |
| Five-minute cooldown | 35 / 137 | −$24.82 | 39 / 103 | 37.9% | −$14.55 |
| Protect gains earlier | 114 / 243 | −$30.94 | 118 / 241 | 49.0% | −$31.13 |
| Confirm reversals longer | 50 / 115 | −$18.76 | 57 / 150 | 38.0% | −$22.52 |
| Higher target | 49 / 186 | −$30.81 | 59 / 186 | 31.7% | −$32.87 |
| Trend and earlier protection | 57 / 127 | −$17.13 | 93 / 181 | 51.4% | −$19.49 |
| Trend and longer confirmation | 37 / 84 | −$12.49 | 58 / 116 | 50.0% | −$7.36 |
| Both exit changes with trend | 61 / 118 | −$17.16 | 82 / 155 | 52.9% | −$13.42 |
| Selective entry and slower re-entry | 23 / 59 | −$9.11 | 41 / 70 | 58.6% | −$2.81 |

**More wins did not produce more dollars won.** In the later window, combining both exit changes with the trend filter raised the winning count from 61 to 82, but total winning dollars fell from $15.09 to $13.15. Smaller losses accounted for the improvement. The selective rule won 41 times for $9.77 and lost 29 times for $12.58. Even at 58.6% wins it lost $2.81. Increasing slippage from 2 to 3 basis points per side left this rule down $9.61 earlier and $3.16 later. This stress changes the cost-scaled signals and therefore which trades occur.

**Forward comparison.** Keep the selective rule fixed for evaluation on fresh samples. Keep the version with both exit changes as a comparison for win count. Track marked net after all costs, mean net per close, gross winning and losing dollars, number of wins and drawdown by symbol across separate days. A smaller loss from fewer trades is useful evidence of churn, but flat exposure earned $0 in this simulation. None of the candidates beat that benchmark across either window.

### What the tests changed

- Round-trip cost for entry checks is the current quoted spread plus two 5 bp fees and two 2 bp slippage charges. Funding accrues separately at the engine's estimated 1 bp per hour. The engine uses the next eligible sampled quote, with displayed liquidity and existing size caps. No profit is booked at a signal or an observed peak.
- Recheck requires the original side's full score threshold at the entry quote and again at the fill. The range and trend rules include this check. The range rule requires the past minute's high-to-low range to cover cost. Trend requires a 15-minute move of at least twice cost in the proposed direction. A quote gap over five seconds resets this evidence. Countertrend requires the same magnitude in the opposite direction.
- Longer reversal confirmation raises minimum reversal age from 180 to 600 seconds and adverse-score persistence from 30 to 90 seconds. Earlier protection requests an exit after giving back half a net gain once the peak reaches half the cost estimate. The higher target changes the cost multiple from 2.5 to 4. The cooldown test waits 300 seconds after a close or cancellation instead of 30.
- Selective entry combines trend, range, longer reversal confirmation and the 300-second cooldown. Both exit changes with trend combines trend, longer reversal confirmation and earlier protection, using the original cooldown.

The replay isolates crypto with a $10,000 initial balance and a daily 10% drawdown setting. It excludes the adaptive AI agent, the historical portfolio halt and manual interventions. It uses recorded flow, reconstructs features and runs the existing decision and fill logic on sampled quotes. All three reconstructed features matched the recorded values to within 0.000001 on 99.5% of early samples and 98.9% of later samples under the original costs. Sampling loses individual tick order, possible fills and some reconnect information. Compare replay rows with each other. The paper ledger remains the source for actual results.

### Reproduce from the saved snapshot

The local files under `data/` hold the frozen API state, the ordered event JSON lines through sequence 2516 and a CSV with one header line. Its columns are sequence, receipt time in milliseconds, symbol, source time in milliseconds, bid, ask, bid size, ask size, flow and three feature values. The quote export ends at sample sequence 582790 and includes only the three Kraken contracts. The [audit script](../nova/tools/analyze_crypto.py) validates the ledger independently of the replay.

```sh
make -f nova/Makefile build/audit-nova-crypto
python3 nova/tools/analyze_crypto.py \
  data/nova-crypto-20261223-state.json \
  data/nova-crypto-20261223-events.jsonl \
  data/nova-crypto-20261223-quotes.csv \
  docs/crypto-trading-2026-12-23.json --split 2026-12-22T20:00:00+00:00
```

## Paper rollout

At 02:30:40 UTC on December 23, the existing paper service reported healthy with the selective entry rules active. The production implementation reproduced the saved deterministic results for both windows and both slippage settings. It also checks the actual fill quote when that quote arrives between samples. The sampled replay cannot test those intervening quotes, so the core tests cover that path.

The PostgreSQL suite passed in the isolated `flux_test` database. The new image also restored a separate copy of the deployed v5 checkpoint and all 2,568 events through that copy's watermark. At rollout, BTC and ETH retained their earlier 180/30-second exit settings. SOL closed under the earlier rule for +$0.1154 before restart. Cash, positions, counters, the 10% daily drawdown limit and renewal deadline reconciled. No change to deployed position size, stop formula or options rules was made.

After restart, each contract warms up independently. The dashboard shows current and earlier fills separately. At 02:31:49 UTC the feeds were connected and all new-rule close counts were zero. AI policy requests had returned HTTP 429 and no crypto AI policy was current. Expired policies block new AI entries while deterministic execution and management of existing positions continue. The replay results above are historical comparisons. Forward profitability is unknown.
