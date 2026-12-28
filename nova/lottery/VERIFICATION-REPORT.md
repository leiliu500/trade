# California Lottery verification

The pasted study names three companion files. Only the text was provided. Each proof below is an independent reconstruction with a separate outcome type, checked with Lean 4.24.0 and Std. Each file can run alone. Production uses C17 and has no Lean dependency.

## Reproduce from the repository root

Browser checks require Playwright and Chromium. Set `CHROMIUM_PATH` if using a local executable.

```sh
make -f nova/Makefile lottery-test
make -f nova/Makefile lottery-sanitize
make -f nova/Makefile lottery-proof LEAN=lean
node nova/tests/lottery.cjs
NOVA_URL=http://127.0.0.1:3001/ node nova/tests/lottery.cjs
```

## Results for the supplied examples

| Game | Lines | Wheel rows | In-pool main sets | All outcomes | Winning outcomes | Gross per play |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Mega Millions | 10 | 53 | 252 | 290,472,336 | 12,588,912 | $1.45976 |
| Powerball | 10 | 32 | 126 | 292,201,338 | 11,750,538 | $0.74905 |
| SuperLotto Plus | 53 | 53 | 252 | 41,416,353 | 1,763,285 | $0.18633 jackpot only |

The estimates use the study's annuities and sales assumptions with Poisson splitting. Mega Millions includes the estimated multiplier. National prize amounts approximate lower tiers in the multi-state games. SuperLotto Plus has no fixed lower-tier credit. Displayed odds and shares are calculated from exact counts, so rounding can differ from the pasted tables.

## Independent proofs

Each file checks its outcome denominator, all twelve match categories summing to that denominator, nine prize counts, winning total, jackpot-only break-even, example line validity and distinctness, coverage of distinct legal lines and invariance to duplicates. Every legal strategy picks one outcome in a duplicate-free list containing that outcome. The wheel checks enumerate every five-subset of that game's pool using position masks, with bit zero denoting the smallest member. Each proof uses kernel reduction or standard tactics.

* [MegaMillions.lean](MegaMillions.lean) checks the candidate-count sum, high-field count, spacing and span, bonus sequence, 50 distinct four-subsets, optional 53-row wheel, lower-prize sum, multiplier bounds from the study's per-mille inputs and both no-split inequalities at $100 million.
* [Powerball.lean](Powerball.lean) checks the 169/168 outcome ratio, national prize sum, no-split inequality at $128 million, coprimality and period, all 61 candidate steps through the tenth acceptance, ten accepted indices and exact outputs, and the 32-row wheel.
* [SuperLottoPlus.lean](SuperLottoPlus.lean) checks the sevenfold scale inequalities, jackpot-only inequality at $8 million, the first four co-winner bounds at exactly three million other plays, the descending pool rule, Mega Number cycle and identity of the 53 lines with the wheel in construction order.

## Implementation checks and limits

* [C tests](../tests/lottery.c) compare all 73 complete lines with sections I.4, II.4 and III.4. They check both appendix lists in order, all 138 wheel rows across games and every four- and five-subset of the three pools. The 53 SuperLotto Plus rows count in both totals.
* The tests exercise every starting phase of Powerball's 1,794-step period, including excluding the first accepted outcome. Additional checks cover Pacific daylight transitions and draw cutoffs, stale and malformed results, fixed sets across dates, jackpot models, all nine SuperLotto Plus shares and zero sales.
* [Browser tests](../tests/lottery.cjs) cover upcoming draws, study mode, per-game methods and counts, wheel views, editable scenarios, saved sets, older saved entries, manual checks and layout down to 320 CSS pixels.
* The proofs check mathematics and specific outputs. They do not establish equivalence with arbitrary C executions, the search order of either greedy algorithm, physical draw fairness, sales, number popularity, the Poisson approximation or future California payouts. All valid lines within one game have equal jackpot probability under the independent uniform draw model.
