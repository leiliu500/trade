# NOVA — C crypto and SPY/QQQ options agents

The replacement runs in the **existing `flux` Docker Compose service, PostgreSQL database and dashboard on port 3001**. It uses separate `nova_perp_checkpoint`, `nova_perp_events` and `nova_perp_equity` tables. Existing `flux_*` tables and the PostgreSQL volume remain intact. The brief, incorrect Alpaca spot trial is retained in its `nova_*` tables, frozen separately; its positions and results are not relabeled as Kraken futures. The current venue-correct ledger starts a separate paper account under schema version 2. The legacy executable is retained in the image for rollback.

**Execution is local paper simulation. There is no private Kraken/Alpaca order submission adapter or real-money trading.** Crypto uses **Kraken perpetual futures only**, via `wss://uws.kraken.com/v2/public` with `asset_class: derivatives`: `PF_XBTUSD`, `PF_ETHUSD`, `PF_SOLUSD`. There is no Alpaca crypto connection. The public Kraken stream works independently of Alpaca credentials. Options use Alpaca's **free indicative** feed at the user's request: quotes are modified and option trades delayed. SPY/QQQ signals use free IEX quotes/trades, which represent IEX rather than consolidated NBBO. Neither free-feed paper returns nor synthetic tests establish executable profitability. No profits or nanosecond broker fills are promised.

## Run on the existing deployment

Configure the private, untracked `.env` file with `ALPACA_API_KEY`, `ALPACA_API_SECRET`, `OPENAI_API_KEY` and the existing `POSTGRES_PASSWORD`. The supplied Alpaca key ID is stored only there. Do not put secrets in tracked files or command arguments.

```sh
docker-compose up -d --build system
docker-compose ps
docker-compose logs --tail=40 system
# Existing dashboard: http://localhost:3001/
```

`nova/compose.yaml` is an optional isolated development harness; it is not needed by the existing deployment. During this implementation it was used temporarily on port 3002. Its services are stopped when the replacement moves to port 3001. It does not replace or delete the original database.

Native dependencies: C17 compiler, make, pkg-config, json-c, libcurl, libpq, libwebsockets and msgpack-c. Build from the repository root:

```sh
make nova
make nova-test
make -f nova/Makefile codec-test sanitize
make nova-bench
FLUX_DATABASE_URL='your-private-database-connection' PORT=8080 ./build/nova paper
```

The default $10,000 paper account caps each crypto position at $100 and each options premium purchase at $500 including modeled fees. `NOVA_CAPITAL`, `NOVA_CRYPTO_SIZE`, `NOVA_OPTION_SIZE`, `NOVA_CRYPTO_FEE_BPS`, `NOVA_OPTION_FEE`, `NOVA_SLIPPAGE_BPS`, `NOVA_DRAWDOWN_PCT`, `NOVA_FUNDING_BPS_HOUR` configure the executable. Compose forwards the first three; add cost/risk overrides explicitly to Compose if needed. Configuration changes are rejected on an existing checkpoint rather than silently rewriting historical accounting. An explicit migration is required to change account economics.

## Agents, indicators and decisions

Five asset groups have independent features, performance, policy memory and deterministic/AI agents. SPY never reads QQQ features or vice versa. The three crypto specialists also have no cross-asset confirmation requirement. Each group permits one shared portfolio position; agent priority rotates after a close. Both agents' entries, exits, fees, realized P&L and skip counts are attributed separately. Outcomes are not directly comparable controlled experiments: the two agents can trade at different times.

Let `F`/`S` be exponentially time-decayed fast/slow midprices, `v` a 20-second EWMA of squared log quote returns, and `n=max(0.0001,sqrt(v))`:

- **Trend impulse:** `tanh((F/S − 1) / n)`. Fast/slow times are 10/60 seconds for crypto, 10/90 for SPY, and 4/60 for QQQ.
- **Pressure absorption:** `tanh(0.7 × pressure + 0.6 × flow)`. Pressure smooths `(bid_size − ask_size)/(bid_size + ask_size)` over three seconds. Kraken trade flow uses the exchange-provided taker side and trade ID for deduplication; trade snapshots do not count as new flow. Alpaca underlying trade flow uses bid/ask classification with a tick-rule fallback. Both use bounded relative-size weighting and a twenty-second decay.
- **Elastic reversion:** `−tanh((mid/S − 1)/(3n)) × (1 − min(0.85,abs(trend)))`.

| Specialist | Trend / absorption / reversion | Entry threshold |
|---|---|---|
| BTC persistence | .62 / .28 / .10 | .25 |
| ETH balanced expansion | .45 / .35 / .20 | .25 |
| SOL flow release | .40 / .50 / .10 | .25 |
| SPY balance/reclaim | .35 / .30 / .35 | .22 |
| QQQ acceleration | .65 / .25 / .10 | .25 |

These combinations are original experimental policies, not claims of scientific novelty or proven edge. Crypto positive signals can open long perpetual positions; negative signals can open short perpetual positions. SPY/QQQ positive scores buy calls, negative scores buy puts. Options remain long-only. Futures sizing is fully collateralized rather than leveraged. Discovery selects four calls and four puts per root from active, tradable, standard 100-share contracts one to seven calendar days out, favoring closer expiration and near-the-money strikes. IEX one-sided closing quotes trigger a latest-trade fallback **only for discovery**. The engine still requires fresh two-sided quotes for fills. Each root's discovery can recover independently. Contracts held by open positions remain subscribed when the universe rolls.

At entry, rank available option candidates by strike distance plus relative spread, enforce a maximum 8% option spread, whole-contract sizing and the premium cap. The quote's displayed ask size caps simulated option fills. Crypto uses at most 25% of displayed opposite-side liquidity, a $1 local-simulation minimum and 50-bps maximum spread. These are simulation assumptions, not broker minimum/precision validation.

## Avoiding permanent inactivity while measuring losses

There is **no historical-profit prerequisite, lifetime exploration-loss gate, or multi-stage promotion gate**. Baseline policies become eligible after twenty valid quotes and twenty seconds. Quiet periods up to two minutes retain decayed features; reconnects reset warmup. Freshness is still checked at execution. Each rejected decision reports its reason: warmup, signal, spread, contract availability, liquidity/budget, session, cooldown, stale data, AI expiry, allocation or portfolio risk. Counters count evaluations, not independent missed opportunities.

Paper fills use a later valid quote at least 100 ms after intent, the ask to buy/cover and bid to sell/short, plus 2-bps adverse slippage. Crypto entry intents expire after thirty seconds and option intents after ten seconds. Entry direction and eligibility are revalidated at fill. Kraken perpetuals assume 5-bps taker fees per side; options assume $0.10 per contract per side as a configurable cost estimate. Futures entry fees debit cash; sale proceeds never inflate collateral on a short. A close credits signed price P&L less exit fee and accrued funding. Equity marks longs to bid and shorts to ask, including expected exit fees and funding. Open futures reserve their full notional; pending orders reserve their budget before any other allocation. The Unified public ticker omits settlement funding, so a configurable **one-bp/hour funding-cost estimate** is accrued on both sides, with no invented funding credits. This is an explicit conservative model, not actual funding reconciliation. No exchange liquidation/margin engine or venue lot-size validation is claimed.

Crypto stops at a 100-bps price decline and targets at least 150 bps or estimated round-trip cost plus 80 bps; maximum hold one hour. Options stop at a 15% premium decline, target 25%, maximum hold twenty minutes. Reversal exits require at least two minutes held. Thirty-second cooldown after a close/cancellation prevents immediate churn. A latched 2% peak-to-current liquidation-equity drawdown stop blocks further entries and requests exits. Stops are not guaranteed loss caps: gaps, stale quotes and absent bid liquidity can delay exits. No fabricated fill is generated when data stops.

Alpaca's clock determines option sessions, holidays and early closes. New entries stop fifteen minutes before close; exits begin five minutes before close. Options need fresh underlying quotes and a current clock. Existing positions continue to be managed even if their AI policy expires. An option position unable to close remains visibly open; expiration settlement/exercise/assignment are not modeled. This is another reason this is a paper laboratory, not a deployable real-money options broker.

## AI skills, tools, knowledge and memory

`nova/skills/ai-policy.md` supplies instructions; `nova/knowledge/{btc,eth,sol,spy,qqq}.md` supplies asset-specific knowledge. Fixed C tools gather `market_snapshot`, `execution_memory`, `asset_knowledge`, then validate `propose_policy`. These are explicit orchestration stages, not arbitrary model-selected shell or broker tools. The model sees only the requested asset, persistent cumulative performance, recent trade outcomes and its previous policy. The bounded recent-event ring is checkpointed; the database retains the full execution ledger.

The model router selects **`gpt-6-luna`** for routine bounded policy reviews and **`gpt-6.2-sol`** when an AI lane has at least ten closes and negative net P&L. This is a cost/complexity choice, not evidence that either model predicts returns. Each asset is reviewed about every ten minutes after warmup. Requests are capped at 1,800 output tokens and 45 seconds. Errors retry after two minutes and never disable deterministic trading. Strict structured output plus independent C validation enforces three nonnegative weights summing to one and thresholds within .18–.65. Policies expire after one hour. AI cannot change capital, fees, stops, session rules, allocation or source code. Incomplete/malformed responses are rejected. Model calls, errors, token counts, model names, revisions and rationales are visible.

## In-memory architecture and persistence

One libwebsockets event loop owns the engine. Three TLS connections ingest Kraken futures JSON, Alpaca SPY/QQQ stock JSON and Alpaca option MessagePack. Kraken public subscriptions have no credentials; Alpaca credentials are sent only to the documented Alpaca hosts. Authentication, subscription acknowledgments, fragmented messages, bounded frames, pings and reconnection backoff are handled in C. The decoder uses the established msgpack-c library, validates nesting/container bounds and supports timestamp extensions. There is no silent OPRA fallback; the selected free feeds are explicit.

The quote decision path uses fixed arrays: 37 instrument slots, five position slots, ten agent statistics records and a 1,024-event ring. It performs no allocation, lock, SQL, filesystem or network operation. Message parsing, TLS, snapshots, HTTP and model requests may allocate outside that path. Snapshot publication acquires a short mutex every 250 ms; it is outside measured quote decisions. Separate workers handle HTTP, discovery/calendar, AI and PostgreSQL. The dashboard polls read-only snapshots, not the live engine's mutable state.

PostgreSQL transactions commit events and the versioned native-ABI checkpoint together. A session advisory lock prevents two NOVA instances sharing the same database account. Cash, positions, agent performance, policies, risk latch and pending intent state survive restart. Quotes are invalidated on restore. ABI/version/configuration mismatches fail startup without resetting the account. Storage failure or event-ring overrun blocks new entries; the process does not silently start a fresh account. The last uncommitted interval can be lost on abrupt termination, so this is **not** a broker-reconciliation protocol. Event and equity tables need operational retention/backups; no automatic data deletion is enabled.

`/api/state` exposes dashboard state without credentials. `/health` checks engine freshness, persistence, crypto quotes and, during an open options session, option data readiness. The dashboard labels stale data and unavailable session clocks. Pending entries, exits, fee-inclusive P&L, each agent's skips, policies and C timing are visible in separate Crypto and Options tabs.

## Validation and replay

Tests additionally cover short-sale cash accounting, buy-to-cover P&L, estimated funding accrual without double counting, Kraken taker-side flow, trade-ID deduplication, snapshot exclusion, and rejection of Alpaca crypto updates. Tests cover nonzero entries on qualifying synthetic paths, losing trades, fee/cash accounting, one-contract liquidity, sparse quote cadence, independent SPY/QQQ features, bearish puts, session exits, risk latching, malformed AI output, stale/future/duplicate quotes, reconnect warmup and MessagePack decoding. Docker builds run those tests plus address/undefined-behavior sanitizers. `build/test-nova-pg` additionally tests checkpoint/event restoration, open positions, latched risk and configuration-change rejection; it requires `NOVA_TEST_DATABASE_URL` pointing to `nova_test` or `flux_test` and creates its own verification schema.

`./build/nova replay file.jsonl` accepts ordered records with `recv_ms` and JSON `data` (Kraken ticker/trade objects for perpetuals; Alpaca arrays for underlying/options). Options replay additionally needs `kind:"contract"` records with `symbol,group,direction,strike,expiry_ms` and periodic `kind:"clock"` records with `open_ms,close_ms`. Groups 3 and 4 represent SPY and QQQ. Replay runs deterministic policies; it does not recreate past AI decisions. Open positions are marked at their final recorded bid instead of inventing a final fill. Raw live market capture is not currently implemented in NOVA; supply an independently recorded dataset for replay.

Synthetic tests establish software behavior, not trading edge. Assess forward realized returns, drawdowns, average trade, sample size and trading costs before any profitability conclusion. Include model/infrastructure expense separately. Free indicative options returns cannot establish executable returns, even over a large sample.

## Official integration references

- [Alpaca option WebSocket / MessagePack](https://docs.alpaca.markets/us/docs/real-time-option-data)
- [Alpaca free indicative feed limitations](https://docs.alpaca.markets/us/reference/optionchain)
- [Alpaca stock streams / IEX](https://docs.alpaca.markets/us/docs/real-time-stock-pricing-data)
- [Kraken Unified WebSocket](https://docs.kraken.com/exchange/api-reference/unified-websocket)
- [Kraken futures ticker](https://docs.kraken.com/exchange/api-reference/unified-ws/ticker)
- [Kraken futures trades](https://docs.kraken.com/exchange/api-reference/unified-ws/trade)
- [Alpaca option contract discovery](https://docs.alpaca.markets/us/reference/get-options-contracts)
- [Kraken derivatives fees and funding](https://support.kraken.com/articles/360048917612-fee-schedule)
- [OpenAI models and cost/complexity guidance](https://developers.openai.com/api/docs/models)
