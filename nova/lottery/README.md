# California Lottery in NOVA

In [Lottery](http://localhost:3001/#lottery), select a game and open **How the lines are selected**. **Dec 2026 study** reproduces the December 28 document *Three Games, Three Mathematics, Three Algorithms*. **Upcoming draws** uses Pacific dates and the latest available estimates. Changing sales or jackpot assumptions affects only the payout display.

| Game | Selection | Complete set | Extra mains-only wheel | What changes across draws |
| --- | --- | ---: | ---: | --- |
| Mega Millions | GreedyMaxCover4-H | 10 lines · $50 | 53 rows | Fixed selection |
| Powerball | Modular Kronecker | 10 lines · $20 | 32 rows | Starting index and previous-result exclusion |
| SuperLotto Plus | Wheel-first | 53 lines · $53 | None | Fixed selection |

Each C17 module defines its own outcome type, main-set counts, twelve match categories, nine winning tiers, algorithm, covering design and payout calculations. The server shares the clock, feed validation and JSON transport. The three [Lean developments](VERIFICATION-REPORT.md) each import only Std.

## Mega Millions

[mega_millions.c](mega_millions.c) calculates `C(70,5) × 24 = 290,472,336` outcomes. A match of j mains has `C(5,j) C(65,5−j)` possibilities with the Mega Ball and 23 times as many without it. The national base amounts below the jackpot sum to $108,295,340 across the outcome space. Weighting them by the [published multiplier odds](https://www.megamillions.com/How-to-Play.aspx) gives an approximate factor of 3.00147. The study's rounded probability intervals imply 2.994–3.018. Only lower prizes receive this multiplier.

The search visits the 145,002 five-number sets in 32–70 with gaps of at least two and span at least 30. Reject any line sharing four mains with an earlier selection. Of those left, take the smallest sum of overlaps, breaking ties lexicographically. Number frequencies here count appearances in the current set only. The ten selections cover 50 distinct four-number subsets. Line i, starting at zero, gets Mega Ball `13 + ((7i+5) mod 12)`. Appendix A provides an optional 53-row design on 33, 39, 44, 47, 52, 56, 60, 64, 67 and 70.

## Powerball

[powerball.c](powerball.c) calculates `C(69,5) × 26 = 292,201,338` outcomes. Starting at one five-match set, each step from j hits to j−1 multiplies the count by `j(59+j)/(6−j)²`. A red ball miss has 25 possibilities. The larger bonus field makes the outcome count exactly 169/168 of the 70/24 geometry. The national lower prizes sum to $93,466,048 across all outcomes. The California model omits Power Play.

Start k at the Pacific date as YYYYMMDD and increment by one **integer** per candidate. Sort the five values `1 + ((ka+b) mod 69)`, pairing (17,29,41,53,61) with (3,11,7,19,13) in order. The Powerball is `1 + ((11k+5) mod 26)`. Require five distinct mains, at least three ≥32, no five-term arithmetic progression, sum 120–240, Powerball ≥14, no exact repeat of the preceding winner and no duplicate of an accepted line. Stop at ten lines. One complete period is 1,794 steps. The study accepts ten from 61 candidates. Appendix B provides an optional 32-row design on 32, 38, 43, 47, 51, 55, 59, 64 and 68.

## SuperLotto Plus

[superlotto_plus.c](superlotto_plus.c) builds Pascal's triangle through row 47. There are `C(47,5) × 27 = 41,416,353` outcomes. The matched count is `C(5,j) C(42,5−j)` for each Mega Number, with 26 possible misses. Every prize pool is shared. Each tier with count c has mean co-winners `λ = S × c / 41,416,353`. Sales changes recalculate all nine expected shares. The dollar estimate includes only the jackpot because the other pool amounts are unknown.

Scan 47 down to 32, skipping multiples of five, and sort the first ten values. The pool is 36, 37, 38, 39, 41, 42, 43, 44, 46 and 47. Repeatedly take the first lexicographic five-subset with the maximum number of uncovered four-subsets. Covering all 210 takes 53 rows. Attach Mega Number `14 + (i mod 14)` in construction order, starting at zero. These are the complete 53 lines.

## Interpreting coverage and payouts

For independent, fair draws, each distinct complete line covers one jackpot outcome. Repeated lines add no coverage. Grouping numbers changes which subsets are covered. It supplies no evidence about what will be drawn or how other players pick numbers.

Every wheel covers all four-subsets of its own pool. If all five winning mains lie in that pool, at least one row matches four or more mains. That condition occurs for 252 of 12,103,014 main sets in Mega Millions, 126 of 11,238,513 in Powerball and 252 of 1,533,939 in SuperLotto Plus. The bonus remains independent. The Schönheim bounds apply to covering every four-subset.

The split model assumes S other independent uniform plays. Jackpot co-winners have Poisson mean `λ = S/N`. Expected share conditional on winning is `−expm1(−λ)/λ`, with limit 1 at zero sales. A jackpot J contributes `J × share/N` per line. The jackpot-only break-even without splits is price × N. With splits and lower-tier credit L the break-even is `(price−L) × N/share`. California pays pari-mutuel prizes. National schedules approximate the lower tiers for the two multi-state games. The estimates exclude taxes and annuity discounting. The study's sales inputs are assumptions.

## Rules and reference inputs

| Game | Main / bonus ranges | Price | Draw days | Entry cutoff / draw (PT) | Study date | Other plays assumed |
| --- | --- | ---: | --- | --- | ---: | ---: |
| [Mega Millions](https://www.calottery.com/en/draw-games/mega-millions) | 1–70 / 1–24 | $5 | Tue, Fri | 7:45 / 8:00 PM | 20261229 | 6,000,000 |
| [Powerball](https://www.calottery.com/en/draw-games/powerball) | 1–69 / 1–26 | $2 | Mon, Wed, Sat | 7:00 / 7:59 PM | 20261228 | 12,000,000 |
| [SuperLotto Plus](https://www.calottery.com/en/draw-games/superlotto-plus) | 1–47 / 1–27 | $1 | Wed, Sat | 7:45 / 7:57 PM | 20261230 | 3,000,000 |

The SuperLotto Plus schedule follows the official FAQ. The study gives the entry cutoff as an approximate draw time. The server computes civil dates using the US Pacific daylight saving rules effective since 2007. The clock never changes the process time zone.

## Reproduce the results

Build from the repository root with a C17 compiler, make, pkg-config, libcurl, json-c and POSIX threads. The standalone program uses no trading credentials or databases.

```sh
make -f nova/Makefile build/nova-lottery
./build/nova-lottery --example
./build/nova-lottery --live
./build/nova-lottery --model powerball 128000000 12000000
```

The dashboard fetches `GET /api/lottery` while visible. Its first request starts a background refresh of the public California Lottery draw results. The server uses a separate HTTPS client without authentication, a fixed host, a five-second timeout per game and a 512 KiB response limit. It checks the game ID, previous and next draw dates, five distinct main numbers and one bonus before using a response. Results are cached in memory. Requests trigger an hourly refresh, or a retry after one minute when waiting for new data. A same-draw cached estimate can lag changes. The public feed may change or be delayed.

A prior result from the study is valid only for the exact pair of dates it describes. After rollover Powerball waits for the correct previous winner. Mega Millions and SuperLotto Plus can show their complete sets while results or jackpot estimates are pending.

`GET /api/lottery/example` is the offline study. `--at UNIX_SECONDS` tests the offline clock. The scenario endpoint accepts a game slug and whole numbers from 0 through 999,999,999,999, for example `/api/lottery/model?game=superlotto-plus&jackpot=8000000&sales=3000000`.

Browser code handles rendering, saved-line storage under `nova.lottery.saved.v1` and private manual result comparisons. Earlier saved picks keep their numbers, dates and method labels. No saved picks go to the server. The app does not purchase or validate tickets.
