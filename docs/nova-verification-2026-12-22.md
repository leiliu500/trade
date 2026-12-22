# NOVA deployment verification — 2026-12-22

The final deployment uses the existing `flux-system-1` Docker service, `flux-postgres-1` PostgreSQL database/volume and port-3001 dashboard. Both containers reported healthy after the final deployment. Temporary validation containers on port 3002 were stopped.

## Final venue routing

- Crypto: `wss://uws.kraken.com/v2/public`, `asset_class: derivatives`, ticker and trade subscriptions for `PF_XBTUSD`, `PF_ETHUSD`, `PF_SOLUSD`. All three received live prices. Crypto has no Alpaca WebSocket connection and does not depend on Alpaca credentials.
- SPY/QQQ underlyings: Alpaca free IEX WebSocket.
- SPY/QQQ options: Alpaca free indicative MessagePack WebSocket. Both connections authenticated/subscribed; discovery selected eight standard contracts per underlying. The equity/options session was closed during verification, so actual market-session option fills remain unverified. Synthetic call/put/session tests passed.
- Execution is local paper simulation. No private exchange/broker orders were submitted.

## Checks completed

- C unit tests: fees, cash, realized/unrealized P&L, independent SPY/QQQ signals, calls/puts, whole-contract liquidity, sparse quotes, invalid/stale/duplicate data, AI validation, risk latch, session exits and warmup.
- Futures tests: short-sale proceeds do not create cash, buy-to-cover P&L, estimated funding accrual without duplicate charging, exchange taker-side trade flow, trade-ID deduplication, snapshot exclusion and rejection of Alpaca crypto-shaped updates.
- MessagePack/JSON tests, compiler warnings as errors, AddressSanitizer and UndefinedBehaviorSanitizer passed in Docker. Legacy FLUX tests also passed during the image build. The host lacked its sanitizer runtime, so sanitizer execution was performed inside Docker.
- PostgreSQL integration tests passed in a uniquely named schema in the existing isolated `flux_test` database: checkpoint/events, open position, cash, latched stop, quote revalidation and rejection of changed account configuration.
- Deployed restart reconciliation preserved all three open **short perpetual** positions and reconciled cash and agent counters. This was separate from the earlier spot-trial recovery check.
- Playwright checks passed for Crypto/Options tabs, Kraken venue labels, desktop/mobile rendering, expanded agent details across polling and disconnected-state presentation. No browser errors or mobile horizontal overflow.
- Final one-million-quote benchmark: **484.1 ns mean outer call / 448.6 ns measured engine path**, max engine observation 138,195 ns. This is a warm in-memory benchmark, excluding decoding, TLS, network, AI and exchange fills; it is not an end-to-end trading-latency claim.

## History and limitations

The original `flux_events` retained **2,280** events. The incorrect, brief Alpaca spot trial retained **45** events in `nova_events`, with its checkpoint preserved separately. Current Kraken/Alpaca history uses `nova_perp_*` tables with checkpoint version 2. Neither spot positions nor spot P&L were converted into futures history.

At the checked snapshot the current ledger had three perpetual entries, all short, and no completed trades. Marked equity was approximately **$9,999.28** on a $10,000 paper account, including estimated closing costs and funding. This establishes activity and accounting behavior, not profitability. Funding is an explicit conservative one-bp/hour cost estimate, not actual settlement reconciliation. Indicative option quotes cannot establish executable OPRA returns. Private order submission/reconciliation, venue lot/minimum validation, liquidation and option expiration settlement remain outside this paper implementation.
