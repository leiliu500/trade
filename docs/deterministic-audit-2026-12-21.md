# Deterministic loss audit and indicator trial

Audit snapshot: **2026-12-21 00:31:40 UTC**. All figures concern local paper
trading of Kraken PF_XBTUSD. The accounting audit reconciled fills, fees,
cash balance, funding and agent ownership.

## Observed losses

Across 152 closed deterministic trades, 6 won after costs. Net P&L was
**−$9.411135**: execution-price gross **−$2.417000**, fees **$6.994072**,
and net funding paid approximately **$0.000063**. Normalized return was
**−13.4553 bps** of entry notional. Execution-price gross already includes
spread, adverse slippage and tick rounding; these are not deducted again.

- Pulse: 151 closed, net −$9.263348.
- Recoil: 1 closed, net −$0.147787. Insufficient evidence to assess this skill.
- Exploration: no closed trades in this account sample.
- 146 of 152 closes were time exits (96.1%), typically after one minute.
- 40 trades had positive execution-price gross P&L but nonpositive net P&L.

The data show fee drag and negative gross trading results, not fees alone.
Code inspection also found that book pressure can exceed the normalized Pulse
threshold even when price is flat. Smoothed win-rate memory reduces size but
does not decide whether a signal covers costs. Raising a normalized signal
threshold alone does not establish an absolute economic edge.

## Fixed indicator hypothesis

The new optional quality decision combines three observed quantities:

| Indicator | Required condition | Purpose |
| --- | --- | --- |
| Cost coverage | Directional observed movement / (round-trip cost + 2 bps) ≥ 1 | Reject small moves relative to execution costs |
| Price confirmation | Side × (midpoint − fast average) / midpoint × 10,000 > 0 | Require continuation for Pulse or recovery for Recoil |
| Book support | Side × displayed pressure ≥ −0.35 | Reject strong opposing top-of-book pressure |

For Pulse, movement is directional fast/slow separation. For Recoil it is the
distance back toward the slow anchor. Round-trip costs include executable
prices, fees and a conservative funding debit. Exploration cannot pass this
filter. No future prices enter the computation. No threshold optimization was
performed. These are hypotheses, not calibrated return forecasts.

## Recorded-quote comparison

The replay used 1,579 quotes from **00:05:13.001–00:31:39 UTC**, with a maximum
gap of 2.001 seconds. Both lanes used the C engine, fixed policy v3 settings,
flat initial positions, empty memory and no AI. Only the quality-filter switch
changed. Each chronological half also restarted independently. Open ending
positions remain marked to market.

| Window | Original entries / closes | Original closed net | Original equity change | Filtered entries / closes | Filtered equity change |
| --- | ---: | ---: | ---: | ---: | ---: |
| Full | 24 / 24 | −$2.005769 | −$2.005769 | 0 / 0 | $0 |
| First half | 12 / 12 | −$1.076945 | −$1.076945 | 0 / 0 | $0 |
| Second half | 12 / 11 | −$1.028269 | −$1.072828 | 0 / 0 | $0 |

The full original replay paid $1.332776 in fees; the filtered lane paid none.
This is **retrospective loss avoidance through inactivity**, not demonstrated
profitable alpha. Price confirmation and book-support checks were covered by
unit scenarios; the observed replay never cleared the initial cost hurdle.
The two later checks therefore have no measured incremental benefit here.

All exported quotes predate explicit market-status fields in the audit. Their
executable status is inferred from the stored engine reason; the exporter and
report flag this limitation. The replay does not reproduce the original mixed
AI/deterministic portfolio, nor does splitting this short diagnostic interval
make it an independent out-of-sample profitability study.

Full machine-readable results, input fingerprint, ending positions and rejection
counts: [deterministic-replay-2026-12-21.json](deterministic-replay-2026-12-21.json).

## Forward validation

Policy **v4 applied at 00:36:45 UTC**, after the position became flat. It enables
the quality filter while retaining policy v3's other settings. The previous
trial is recorded as operator-superseded, not retained. At the initial 00:37:05
check, the account audit passed and the new trial had no closed trades; no
forward profitability conclusion was available.

Use a versioned paper trial with the existing fixed risk limits and rollback
controls. Apply only while flat; preserve account and skill memory. Require at
least twenty deterministic closes, positive net returns and an uncertainty
buffer as well as the overall trial criteria before retention. AI-only profits
and zero trades cannot establish indicator effectiveness. Inactivity and the
two-hour deadline can end an inconclusive trial. The dashboard exposes indicator
values, the first failed check and the recent gross/fee/funding breakdown.
