# BTC/ETH feed timing and indicator design

This is a contemporaneous **120-second** public Kraken WebSocket v2 sample from the EC2 host on December 19, 2026. The full summary, exact start time, sample counts, and percentiles are in [feed-profile-2026-12-19.json](feed-profile-2026-12-19.json). It is too short to establish normal conditions, profitable signals, or an optimal execution horizon.

| Observed quantity | BTC/USD | ETH/USD |
|---|---:|---:|
| Quote updates received | 1,378 | 2,031 |
| Quote updates/second, average | 11.48 | 16.92 |
| Quote arrival gap, median | 10.29 ms | 0.120 ms |
| Quote arrival gap, 95th percentile | 376.97 ms | 341.29 ms |
| Apparent quote age at receipt, median | 81 ms | 80 ms |
| Apparent quote age at receipt, 95th percentile | 150 ms | 135 ms |
| Trade rows / trade messages | 164 / 60 | 39 / 18 |
| Spread, median | 0.021 bps | 1.091 bps |
| Absolute 1-second midpoint move, 95th percentile | 1.35 bps | 1.89 bps |
| Absolute 30-second midpoint move, 95th percentile | 4.94 bps | 4.14 bps |

Very short arrival gaps occur in bursts. They do not imply independently tradable microsecond opportunities. The roughly 80 ms apparent quote ages include exchange clock offset, exchange processing, transport and local receipt; they are **not synchronized one-way network latency measurements**. Trade rows can arrive in a shared message. Arrival gaps use a monotonic local clock; apparent ages use wall-clock timestamps.

Price movements use a 100 ms as-of grid with no future quote substitution and exclude grid points whose latest received quote is over one second old. These are descriptive absolute midpoint moves, not executable profits, signal-conditioned forecasts, or evidence of market efficiency. Overlapping return windows are correlated. The report's sample counts differ across horizons due to endpoint freshness and the finite capture duration.

## Practical choice

- **Microsecond/µs:** same unit, one millionth of a second. Appropriate as a computation-latency target for the in-memory C engine. This public-feed/EC2 setup does not justify claiming microsecond execution or predictive horizons.
- **Millisecond/ms:** one thousandth of a second. Process incoming events immediately and evaluate portfolio decisions every **100 ms** by default. The existing 1–1,000 ms setting remains available, but more timer ticks do not create new information. A busy period may justify profiling a shorter cadence; this sample is not a comparative execution benchmark.
- **Seconds:** use **0.5 s / 3 s flow and microprice half-lives**, **1 s quote-response half-life**, and a **15 s slow drift time constant**. Consider holding-time parameters separately from the timer interval. The current maximum hold remains 120 seconds; it is a risk limit, not a tested optimal exit.

Configured fees are 80 bps per side, with 2 bps slippage per side: approximately **164 bps plus spread** per round trip. That greatly exceeds the sampled 1–30-second price moves. These observations do not support turning on trades merely by shortening the interval. The engine can correctly remain flat. No parameter or fee was reduced to manufacture trades.

## Implemented indicators

The C implementation (`pulse-multiwindow-v2`) adds event-volume flow agreement, observed quote response, freshness-weighted persistent microprice, multi-scale drift agreement, and a cost-coverage gate. The [README](../README.md#custom-indicator-suite) defines every formula and decision threshold. The dashboard exposes these values and the age of the last received trade.

The earlier timer-ratio flow indicator averaged `(buy-sell)/(buy+sell)` and injected zero when a timer interval had no trade. At higher timer frequencies this changed the signal despite the same economic trade flow. The replacement decays actual signed volumes at event timestamps. A regression test compares 10 ms and 100 ms decisions on an identical timestamped trade stream, including opposing fast/slow flows. Other tests check quote-response direction/decay and freshness weighting. Price-sampled indicators and actual fills can still differ across cadences.

These are custom combinations of established microstructure ideas, not claimed scientific discoveries or proven alpha. Validation requires longer chronological holdouts, representative volatility/liquidity regimes, realistic execution delays, actual fees, and forward paper trading with frozen parameters. The small sample above informed engineering time scales, not fitted score weights.

Protocol references: [Kraken ticker v2](https://docs.kraken.com/api/docs/websocket-v2/ticker/) publishes BBO updates; [trade v2](https://docs.kraken.com/api/docs/websocket-v2/trade/) supplies taker direction and can batch trades.
