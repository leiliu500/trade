# Deployment verification — 2026-12-21 UTC

The new FLUX service and PostgreSQL are deployed and healthy at http://18.145.50.118:3001/ . The previous perplab services are stopped, with their volumes retained. Old source is recoverable from `archives/restart-20261221T063500Z/source.tar.gz` or Git commit `9ff2c63`.

## Completed checks

- 56 C checks passed with `-Wall -Wextra -Wpedantic -Werror`.
- Docker build passed AddressSanitizer and UndefinedBehaviorSanitizer checks. Host sanitizer execution was unavailable because the host lacks `libasan.so.6`; validation was completed inside Debian build containers.
- Unified Kraken ticker/trade streams delivered fresh BTC, ETH and SOL data.
- OpenAI Responses API reviews succeeded using `gpt-6.1-terra`; asset-specific weight arrays passed independent validation and were persisted.
- PostgreSQL retained the same account start time, position/performance state and increasing counters through controlled replacement of the service.
- A second engine was rejected with `Another engine owns this PostgreSQL account`.
- 1,196 captured packets were exported and replayed through the same C engine. Replay processed 605 valid quotes and produced 12 deterministic champion entries. The replay is deterministic in trading calculations, but runtime latency measurements are inherently variable. AI is disabled in offline replay.
- Headless Chromium checked the public desktop and mobile dashboard: no JavaScript errors and no horizontal mobile overflow.
- Final observed audit and capture drop counts were zero.

## Measured performance and limitations

An enabled-engine, 1,000,000-quote benchmark averaged **1,559.5 ns** per iteration, including paper position management. The observed worst sample was 2,553,231 ns, illustrating scheduling variability. This is not a real-time scheduling guarantee.

At the final deployment check, live quote processing averaged **5,901 ns**, and the logarithmic histogram's P99 upper bound was **32,768 ns**. These measurements exclude JSON parsing, WebSocket/TLS, network transit, AI inference and venue execution. An earlier 391 ns benchmark used a halted engine; the enabled-engine result above supersedes it.

The short captured replay lost **$5.61** after estimated execution costs. At the final live-paper check, account net P&L was approximately **−$15.16 on $10,000**, including preview activity. These are smoke tests, not a statistically meaningful strategy evaluation. No overall profitability is established, and AI/hosting costs are not included in trading P&L.

The preview exposed excessive early reversal exits. The final policy requires a longer holding period and adverse price movement for signal-driven exits, while price stops remain immediate on fresh quotes. Prior losses were retained. Future forward results must evaluate this change; a favorable short replay would not be sufficient proof.

The deployed backend is C and PostgreSQL. Browser presentation is plain JavaScript/CSS/HTML. This is a paper trading laboratory with bounded policy adaptation, not a completed real-money execution platform. Private Kraken order/fill reconciliation, venue-native protective controls, explicit funded risk limits and sustained forward evidence remain prerequisites for real-money operation.
