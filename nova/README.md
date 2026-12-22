# NOVA — C crypto and SPY/QQQ options agents

The replacement runs in the **existing `flux` Docker Compose service, PostgreSQL database and dashboard on port 3001**. It uses separate `nova_perp_checkpoint`, `nova_perp_events` and `nova_perp_equity` tables. Existing `flux_*` tables and the PostgreSQL volume remain intact. The brief, incorrect Alpaca spot trial is retained in its `nova_*` tables, frozen separately; its positions and results are not relabeled as Kraken futures. The venue-correct ledger retains its original account identity; checkpoint version 4 migrates version-2 and version-3 accounts without resetting cash, positions or history. The legacy executable is retained in the image for rollback.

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

Version 3 uses **different feature definitions**, not just weights, for each market family. Features update at most once per elapsed second from a bounded 120-observation path; recent calculations use at most 60 seconds. Data gaps are not interpolated. Noise estimates normalize squared price changes by elapsed time. Scores are heuristics, not predicted return or calibrated win probability.

| Specialist | Feature meanings, in order | Weights | Threshold |
|---|---|---|---|
| BTC | Cost-scaled displacement / path persistence / taker-flow response | .50 / .35 / .15 | .25 |
| ETH | Cost-scaled displacement / path persistence / taker-flow response | .45 / .35 / .20 | .25 |
| SOL | Cost-scaled displacement / path persistence / taker-flow response | .40 / .35 / .25 | .25 |
| SPY | Anchor acceptance / anchor reclaim / range rejection | .50 / .30 / .20 | .25 |
| QQQ | Range expansion / directional efficiency / pullback resumption | .45 / .35 / .20 | .25 |

Crypto displacement is normalized by estimated round-trip costs; path persistence and real taker flow are discounted when the price range is small relative to costs. Static imbalanced book depth alone cannot enter. SPY uses observed IEX trade VWAP when available, otherwise a labeled quote-average anchor; late starts and reconnects mark observation as partial-session. Neither anchor is consolidated market VWAP. QQQ measures breakout distance, directional path efficiency and pullback recovery independently of SPY. Features contribute to a score; there is no requirement for all three to confirm.

These combinations are original experimental policies, not claims of scientific novelty or proven edge. Crypto positive signals can open long perpetual positions; negative signals can open short perpetual positions. SPY/QQQ positive scores buy calls, negative scores buy puts. Options remain long-only. Futures sizing is fully collateralized rather than leveraged. Discovery selects four calls and four puts per root from active, tradable, standard 100-share contracts one to seven calendar days out, favoring closer expiration and near-the-money strikes. IEX one-sided closing quotes trigger a latest-trade fallback **only for discovery**. The engine still requires fresh two-sided quotes for fills. Each root's discovery can recover independently. Contracts held by open positions remain subscribed when the universe rolls.

QQQ entry revision `QQQ sustained entry v3.1` now adds observed-path confirmation for both agents: twenty observations spanning twenty seconds, direction-adjusted efficiency feature at least .20, a move established five seconds earlier above noise/spread, and no current retracement greater than one noise unit. Gaps over five seconds restart the evidence window; sampled features expire for entry after two seconds. The frozen score threshold and setup are rechecked at fill, with actual fill-time features recorded. These are fixed research defaults, not demonstrated profitable parameters. SPY/crypto entry rules and existing exit policies are unchanged. Entry-event reasons identify the new cohort; aggregate v3 results retain earlier losses. See [QQQ policy](knowledge/qqq.md).

At entry, rank available option candidates by strike distance, relative spread and proximity to three days expiry for SPY or four for QQQ, enforce a maximum 8% option spread, whole-contract sizing and the premium cap. The quote's displayed ask size caps simulated option fills. Crypto uses at most 25% of displayed opposite-side liquidity, a $1 local-simulation minimum and 50-bps maximum spread. These are simulation assumptions, not broker minimum/precision validation.

## Avoiding permanent inactivity while measuring losses

There is **no historical-profit prerequisite, lifetime exploration-loss gate, or multi-stage promotion gate**. Baseline policies become eligible after twenty valid quotes and twenty seconds. Quiet periods up to two minutes retain decayed features; reconnects reset warmup. Freshness is still checked at execution. Each rejected decision reports its reason: warmup, signal, spread, contract availability, liquidity/budget, session, cooldown, stale data, AI expiry, allocation or portfolio risk. Counters count evaluations, not independent missed opportunities.

Paper fills use a later valid quote at least 100 ms after intent, the ask to buy/cover and bid to sell/short, plus 2-bps adverse slippage. Crypto entry intents expire after thirty seconds and option intents after ten seconds. Entry direction and eligibility are revalidated at fill. Kraken perpetuals assume 5-bps taker fees per side; options assume $0.10 per contract per side as a configurable cost estimate. Futures entry fees debit cash; sale proceeds never inflate collateral on a short. A close credits signed price P&L less exit fee and accrued funding. Equity marks longs to bid and shorts to ask, including expected exit fees and funding. Open futures reserve their full notional; pending orders reserve their budget before any other allocation. The Unified public ticker omits settlement funding, so a configurable **one-bp/hour funding-cost estimate** is accrued on both sides, with no invented funding credits. This is an explicit conservative model, not actual funding reconciliation. No exchange liquidation/margin engine or venue lot-size validation is claimed.

Crypto stop distance is `min(100, max(2 × estimated costs, 4 × observed noise))` bps; target is `max(policy cost multiple × costs, 5 × noise)` bps. Default target multiple is 2.5. Maximum hold remains one hour. SPY premium stop/target floors are 12%/12%; QQQ 15%/18%, with targets at least twice estimated costs and a twenty-minute maximum hold. Crypto baseline reversal minimum age/confirmation are 180s/30s; SPY 120s/20s; QQQ 180s/30s. Adverse score must persist; a contrary observation or gap over five seconds restarts confirmation. Stops, session exits and risk exits override minimum age. Net-gain protection arms only after observed net MFE reaches 1.5× entry costs and requests an exit on a sufficiently large retracement; next-quote fills can still lose.

All entry policies and management parameters are frozen per position. A thirty-second cooldown remains after closing/cancellation. The latched 2% portfolio drawdown stop, realistic fee/slippage/funding accounting and liquidity/freshness checks remain active. Stops do not guarantee a loss cap. Retained version-2 positions keep their original management rules until closing and are excluded from version-3 outcome statistics.

An explicitly authorized paper-account resume is available through `./build/nova resume-paper`. Stop the paper service first: this command requires its exclusive database lock and rejects open positions, pending orders, unhealthy stored state, nonpositive cash, or an account that is not halted. It atomically records a `PORTFOLIO` / `risk_resume` event and re-arms the existing percentage stop from current cash/equity. Cash, capital, trade history, performance and historical maximum drawdown are retained. `/api/state` exposes the current `risk_peak` and `current_drawdown_pct` separately from historical `max_drawdown_pct`. Ordinary restarts and reconnects never clear the latch. This is a one-time operator action, not automatic renewal after losses.

**Daily paper-testing mode:** the user-selected limit is **10% peak-to-current drawdown per UTC risk window**. Configure it explicitly while the service is stopped using `./build/nova daily-paper-risk 10`. This stores the override independently of the account's immutable capital/cost configuration. Enabling it retains the current peak, positions, cash and any existing halt; it does not erase losses. Each midnight UTC becomes eligible for renewal. Renewal waits for all positions and pending orders to clear and for healthy persistence/positive cash. New entries pause during that wait; open positions keep their normal protective, session and maximum-hold exits. Pending entries are cancelled at their next fill check or timeout. Once flat, the engine records `risk_daily_reset`, starts the peak from current equity and clears the prior day's halt. Missed days do not accumulate allowances, and same-day restarts never renew the limit. The historical max records the largest within-window drawdown; cumulative net P&L and the complete equity history remain intact. A 10% threshold is not a guaranteed loss cap: gaps and delayed fills can exceed it.

Checkpoint version **4** appends this persisted daily-risk state and accepts the exact v2/v3 checkpoint layouts. Strategy version remains **3**, with its original policy/outcome attribution. Old v3 binaries cannot read the expanded checkpoint; keep a backup and coordinate any rollback rather than downgrading the running image alone. Migrating a checkpoint does not automatically enable daily mode; only the explicit configuration command does so. API/dashboard fields include the effective `drawdown_limit_pct`, `daily_risk_enabled`, `risk_next_reset_ms`, `risk_renewal_pending`, and the UTC schedule.

Alpaca's clock plus calendar determines the actual session open and close, including early closes and DST; session anchors no longer use `now - 1`. New entries stop fifteen minutes before close; exits begin five minutes before close. Options need fresh underlying quotes and a current clock. Existing positions continue to be managed even if their AI policy expires. An option position unable to close remains visibly open; expiration settlement/exercise/assignment are not modeled. This is another reason this is a paper laboratory, not a deployable real-money options broker.

## AI skills, tools, knowledge and memory

`nova/skills/ai-policy.md` supplies instructions; `nova/knowledge/{btc,eth,sol,spy,qqq}.md` supplies asset-specific knowledge. Fixed C tools gather `market_snapshot`, `execution_memory`, `asset_knowledge`, then validate `propose_policy`. These are explicit orchestration stages, not arbitrary model-selected shell or broker tools. The model sees only the requested asset, lifetime and version-3 performance, contract candidates for options, and paired entry/exit metadata: entry price/fee/time, holding time, features, policy revision/weights, costs and observed net MFE/MAE. Greeks/IV are explicitly unavailable and never fabricated. It also sees its previous policy. The bounded recent-event ring is checkpointed; the database retains the full execution ledger.

The model router selects **`gpt-6-luna`** for routine bounded policy reviews and **`gpt-6.2-sol`** when an AI lane has at least ten version-3 closes and negative version-3 net P&L. This is a cost/complexity choice, not evidence that either model predicts returns. Each asset is reviewed about every ten minutes after warmup. Requests are capped at 1,800 output tokens and 45 seconds. Errors retry after two minutes and never disable deterministic trading. Strict structured output plus independent C validation enforces three nonnegative weights summing to one and thresholds within .18–.65. AI additionally chooses reversal minimum age (120–600s), continuous confirmation (15–90s), and target-cost multiple (2–4). Policies expire after one hour for new entries; open positions retain their frozen parameters. AI cannot change capital, fees, protective stops, session rules, allocation or source code. Incomplete/malformed responses are rejected. Model calls, errors, token counts, model names, revisions and rationales are visible.

## In-memory architecture and persistence

One libwebsockets event loop owns the engine. Three TLS connections ingest Kraken futures JSON, Alpaca SPY/QQQ stock JSON and Alpaca option MessagePack. Kraken public subscriptions have no credentials; Alpaca credentials are sent only to the documented Alpaca hosts. Authentication, subscription acknowledgments, fragmented messages, bounded frames, pings and reconnection backoff are handled in C. The decoder uses the established msgpack-c library, validates nesting/container bounds and supports timestamp extensions. There is no silent OPRA fallback; the selected free feeds are explicit.

The quote decision path uses fixed arrays: 37 instrument slots, five position slots, ten agent statistics records and a 1,024-event ring. It performs no allocation, lock, SQL, filesystem or network operation. Message parsing, TLS, snapshots, HTTP and model requests may allocate outside that path. Snapshot publication acquires a short mutex every 250 ms; it is outside measured quote decisions. Separate workers handle HTTP, discovery/calendar, AI and PostgreSQL. The dashboard polls read-only snapshots, not the live engine's mutable state.

PostgreSQL transactions commit events and the versioned native-ABI checkpoint together. A session advisory lock prevents two NOVA instances sharing the same database account. Cash, positions, agent performance, policies, risk latch and pending intent state survive restart. Quotes are invalidated on restore. Exact known version-2 and version-3 layouts migrate to checkpoint version 4, which appends persisted daily-risk settings. Other ABI/version/configuration mismatches fail startup without resetting the account. Version-2 AI policies are invalidated for new entries because the feature meanings changed; existing positions retain captured version-2 weights. Version-3 policies and outcome history are preserved. Back up the database before upgrade; older binaries cannot read version-4 checkpoints. Storage failure or event-ring overrun blocks new entries; the process does not silently start a fresh account. The last uncommitted interval can be lost on abrupt termination, so this is **not** a broker-reconciliation protocol. Event and equity tables need operational retention/backups; no automatic data deletion is enabled.

`/api/state` exposes dashboard state without credentials. `/health` checks engine freshness, persistence, crypto quotes and, during an open options session, option data readiness. The dashboard labels stale data and unavailable session clocks. Pending entries, exits, fee-inclusive P&L, each agent's skips, policies and C timing are visible in separate Crypto and Options tabs. Feature labels are market-specific, and lifetime and version-3 results appear together so the upgrade cannot hide previous losses.

## Validation and replay

Tests additionally cover short-sale cash accounting, buy-to-cover P&L, estimated funding accrual without double counting, Kraken taker-side flow, trade-ID deduplication, snapshot exclusion, and rejection of Alpaca crypto updates. Tests cover nonzero entries on qualifying synthetic paths, losing trades, fee/cash accounting, one-contract liquidity, sparse quote cadence, independent SPY/QQQ features, bearish puts, session exits, risk latching, malformed AI output, stale/future/duplicate quotes, reconnect warmup and MessagePack decoding. Docker builds run those tests plus address/undefined-behavior sanitizers. `build/test-nova-pg` additionally tests checkpoint/event restoration, open positions, latched risk and configuration-change rejection; it requires `NOVA_TEST_DATABASE_URL` pointing to `nova_test` or `flux_test` and creates its own verification schema.

`./build/nova replay file.jsonl` accepts ordered records with `recv_ms` and JSON `data` (Kraken ticker/trade objects for perpetuals; Alpaca arrays for underlying/options). Options replay additionally needs `kind:"contract"` records with `symbol,group,direction,strike,expiry_ms` and periodic `kind:"clock"` records with `open_ms,close_ms`. Groups 3 and 4 represent SPY and QQQ. Replay runs deterministic policies; it does not recreate past AI decisions. Open positions are marked at their final recorded bid instead of inventing a final fill. A bounded 2,048-record ring now records at most one quote per instrument per second with price, displayed size, flow and features; the PostgreSQL worker writes `nova_market_samples` outside the hot path. This is sampled observation, not tick-complete capture: sequence gaps indicate ring overruns. These rows are not the full replay protocol (contract/session/trade events and original AI decisions are required separately). Do not claim a faithful alternate-exit backtest from sampled quotes alone.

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
