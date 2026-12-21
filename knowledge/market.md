# Market and execution knowledge

Only `PF_` linear perpetuals with unit contract size are supported. No spot,
dated futures, inverse contracts, real-order endpoints, or exchange credentials
exist in this build. A short position is a signed derivative position.

Kraken public REST `instruments` supplies contract precision and tick size at
startup. Quotes arrive through the Unified WebSocket `ticker` channel at
`wss://uws.kraken.com/v2/public`, with `asset_class: derivatives`. Its `timestamp`
dates each streamed quote; ticker updates are generated on trade events, so this
is not a full order-book feed. The WebSocket `instrument` channel updates market
status. REST ticker requests supply the initial funding reference and refresh
the funding rate every 60 seconds; those quotes never enter the trading loop.
REST `serverTime` timestamps that reference snapshot, not `lastTime`.

Reject wrong symbols, missing quote fields, malformed numbers, duplicate
timestamps, stale quotes and crossed books. The public WebSocket ticker does not
supply mark price, so local paper valuation uses the streamed bid/ask midpoint.
Unchanged prices can be valid new snapshots.

Paper market fills cross the spread and add adverse slippage, rounded to the
instrument tick. Entries cap quantity at a fraction of displayed top-of-book
size and round down to contract precision. Exits assume full execution at the
modeled adverse price; they do not simulate a deeper book or partial fills.
Fees apply on each side. Funding approximates continuous accrual using the last
observed relative hourly rate and mark. This is not Kraken settlement accounting.
Balance is collateral plus realized cash flow. Equity includes unrealized P&L;
notional/leverage reserves simulated margin. There is no exchange liquidation
model, queue position, order latency simulation, or collateral conversion.

For loss analysis, execution-price gross P&L already contains spread, slippage
and tick rounding. Net subtracts the two fees and funding; do not subtract
execution costs a second time. At configured 5 bps per-side fees and 1 bps
per-side slippage, a flat-price round trip costs at least approximately 12 bps,
plus spread/rounding and any funding debit. A normalized signal can be large
while the absolute price move is too small to cover those costs. Neither past
movement nor an order-book imbalance is a forecast of the next price move.

Sources verified December 20, 2026:
- https://docs.kraken.com/exchange/api-reference/unified-websocket
- https://docs.kraken.com/exchange/api-reference/unified-ws/ticker
- https://docs.kraken.com/exchange/api-reference/unified-ws/instrument
- https://docs.kraken.com/api-reference/market-data/get-ticker-by-symbol
- https://docs.kraken.com/exchange/api-reference/futures-rest
- https://support.kraken.com/articles/360024809011-api-testing-environment-derivatives

Kraken states that the public demo environment was decommissioned. This project
uses local paper fills and public Kraken market data, as selected by the user.
