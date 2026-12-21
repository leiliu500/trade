# PerpLab

C17 local paper trading for Kraken linear perpetuals. The default market is
`PF_XBTUSD`. Public WebSocket quotes drive simulated long/short positions;
PostgreSQL persists account state, decisions, and fills. There is no real-money
order submission.

## Dashboard

Open **http://18.145.50.118:3001** in your browser, or **http://localhost:3001**
on the server. Docker publishes port **3001** on all host interfaces for direct
browser access. It shows equity/P&L, the position, recent fills, agent telemetry,
signals, configured risk limits, and measured decision/persistence timings.
Updates are pushed every two seconds; stale quotes and connection failures are
visibly marked. Chart points are sampled stored decisions, not every tick.
CSV export contains the latest 1,000 fills; the table shows the latest 100.

The **System execution** panel shows quote freshness, accepted ticks, the latest
decision, blocked decisions, paper entry/exit counts, the latest fill and its
decision maker, and database/commit status. These are observed engine and
database values, not inferred exchange order acknowledgements.

The **Latency by agent** panel covers the Deterministic Agent, Trading AI Agent,
and Reviewer AI Agent. Each metric shows its last sample, rolling mean and p95,
sample count, and last measurement time. Rolling summaries use the latest 128
samples, measured with monotonic clocks:

- **Decision:** local rules/shared risk evaluation excluding paper fill work;
  for the two AIs, request start through response validation, including network
  time and failed attempts. The deterministic controller also checks AI entries.
- **Execution:** local sizing and simulated fill calculation/account mutation,
  excluding persistence. For the reviewer, the full audit/review cycle through
  its database commit, excluding the separate timing telemetry write.
- **Trading:** receipt of the complete local WebSocket quote at parsing start
  through the committed paper fill. Includes parsing, local queueing, decision,
  execution, and persistence; excludes transit before local receipt. AI entries
  additionally show **AI signal → durable entry**, including its original input
  quote's queueing, inference, and subsequent waiting for an eligible entry.
- **Fill commit:** database persistence time for fills decided by that agent.
  Policy request-to-application time is shown for the reviewer, including waiting
  until flat; the reviewer's trading latency is **N/A** because it does not trade.

Fill timings belong to the decision maker: deterministic entries and all current
exits appear under Deterministic; AI-supplied entries appear under Trading AI.
Aligned/disagreeing AI advice does not transfer ownership. No historical timing
is fabricated: absent samples show a waiting state. Engine timing counters reset
on restart; AI decision counters also reset on policy reload. Reviewer counters
persist. These are instrumented wall-clock durations, not exchange order or pure
CPU timings, and should be compared within the same stage and agent.

Every fill now records its **entry agent**, **decision agent**, and **AI
influence**. The dashboard displays the entry owner and exit decision maker
separately, including in CSV exports. Pulse, recoil, and exploration belong to
the Deterministic Agent. An AI entry is counted only when AI supplied the entry
direction selected by the engine. Aligned AI advice or an AI-driven size
reduction does not change ownership of a deterministic entry.

All current exits use the Deterministic Agent's shared exit rules (stop loss,
take profit, time limit, and risk limit), including exits from AI-owned trades.
Those rules remain active when deterministic **entries** are disabled; the AI
worker currently has no exit-decision action.

**Agent performance** uses all persisted fills, independently of chart range or
table filters. Closed net P&L, closed count, win rate, and average net per trade
are credited once to the agent that opened each trade, after entry/exit fees and
modeled funding. Fees paid also include fees on still-open trades. Open
unrealized P&L is the mark-to-entry value before entry fees and funding. Exit
decision counts are shown separately, so a deterministic exit of an AI trade
does not transfer that trade's P&L to the Deterministic Agent. Both agents share
one account and position; these are attribution statistics, not independent
strategy backtests. Agents with no closed trades show no win rate or average.

Existing fills are migrated using their recorded entry skill and known exit
reasons. Unknown historical origins remain unattributed. Historical AI influence
is marked **not recorded**, rather than reconstructed from current advice.
Account state and trading policies are preserved by this migration.

The dashboard is a separate Python HTTP service with local HTML/CSS/JavaScript.
It uses a dedicated SELECT-only PostgreSQL role. The trading engine remains C17;
dashboard requests do not call or control it. Telemetry is published outside
`engine_step`, at most once per second plus fills. AI counters reset on engine
restart, while account and fill totals persist.

For a new deployment or after recreating the PostgreSQL volume:

```sh
docker-compose build system dashboard
docker-compose up -d postgres system
python3 dashboard/provision.py
docker-compose up -d dashboard supervisor
```

The provisioning script generates `DASHBOARD_DB_PASSWORD` and
`SUPERVISOR_DB_PASSWORD` locally if absent, keeps `.env` private, and grants
separate dashboard/read and supervisor/policy permissions. Run it after
the updated engine initializes its schema. Existing account data is preserved.
The dashboard build runs HTTP tests; the engine build runs its existing test and
sanitizer suites. `tests/dashboard-browser.cjs` exercises a running dashboard
using Playwright (`PLAYWRIGHT_MODULE` and `CHROMIUM_PATH` may select installed tools).

## Run

Configure `OPENAI_API_KEY` and `POSTGRES_PASSWORD` in `.env`, following
`.env.example`. The existing deployment already has local credentials configured.
Keep that file private.

```sh
docker-compose up -d --build
docker-compose ps
docker-compose logs --tail=50 system
docker-compose exec -T system /app/build/perp report
```

Stop without deleting persistent data:

```sh
docker-compose stop
```

The compose deployment enables both deterministic and AI agents. Initial settings use the
`system.command` arguments in `compose.yaml` to configure them independently with
`--deterministic on|off` and `--ai on|off`. Once adaptive policies exist, the last
applied policy is authoritative for adjustable settings and survives restarts.
Disabling entries preserves position exits. Strategy and account settings live
in `config/paper.json`; rebuild the image after changing bundled configuration.
Changing the market or initial balance requires a separate database.

## Automatic performance review

See [the deployment performance audit](docs/performance-audit-2026-12-20.md) for
measured results, initial trial settings, and completed verification.

The separate **Performance review agent** audits fills against the account,
reviews the latest forty closed trades by entry agent and skill, and can request
one bounded policy trial. It does not place orders. The dashboard shows the
accounting audit, active/pending policy versions, actual settings, trial sample,
cost-inclusive returns, review history, and recorded observations. Every new
fill and CSV row carries `policy_version`; historical fills are version 0.

The loop is **audit → AI hypothesis → strict validation → paper trial → evaluate
→ retain or restore**. Reviews use structured JSON and independent Python/C
validation. A review can change at most four settings. It can adjust deterministic
entry thresholds/skills, entry timing, AI confidence/priority and curated skill
profiles, read-only market/skill-memory inputs, indicator knowledge, and memory
weighting. Costs remain visible to the trading AI. The reviewer cannot change
credentials, code, endpoints, order budgets, leverage, fee assumptions,
stop/take thresholds, or account loss limits. Exit decisions remain deterministic.
`memory_weight` scales the existing historical win-rate size adjustment; it
does not retrain model weights or rewrite trading history. Reviewer observations
and measured trial outcomes are appended to separate memory tables.

Policy changes apply only while flat. The engine restarts its AI worker with the
new profile/knowledge, acknowledges application, and restores the last applied
version after a restart. During a trial, a missing reviewer heartbeat for over
two minutes blocks further entries once flat; existing exit rules continue.
The supervisor uses a session lock so only one reviewer can publish policies.
Its database role can read performance and write policy/review records, but
cannot modify fills, account balances, raw engine state, or policy applications.

Reviews occur no more often than every five minutes. Policy changes are at least
fifteen minutes apart, with at most six trials per rolling day. Each trial uses
the prior forty completed trades as its recorded baseline. Retention requires:

- At least twenty completed trades under the trial version.
- Positive net P&L after simulated fees, slippage, spread and funding.
- Net return per entry notional at least two basis points above baseline.
- Mean per-trade net basis points minus twice its standard error above zero.

Automatic restoration occurs after a $5 closed-trade loss, deterioration of more
than two basis points after twenty trades, no completed trade for thirty minutes,
or two hours without meeting retention criteria. The engine's fixed risk limits
remain in force throughout. Rollbacks create a new version containing the exact
parent policy; trial results remain in history. These heuristic checks are
conservative paper filters, **not a statistical proof of improvement**: windows
are sequential, market conditions change, samples are small, and repeated
testing creates selection bias. AI API charges are tracked as tokens in review
records but are not included in trading P&L.

Stop automatic review and request the original baseline without erasing data:

```sh
docker-compose stop supervisor
docker-compose run --rm --no-deps supervisor python3 -m supervisor.control restore-baseline
```

The restore waits for a flat position. Confirm the requested version is applied
on the dashboard. To resume reviews, run `docker-compose up -d supervisor`.
Stopping the reviewer alone leaves the last applied policy in place; an
unfinished trial will stop opening positions when its heartbeat expires.

Supervisor unit tests run in the dashboard image build. Database lifecycle
tests use only connection-local temporary tables and mocked AI responses:

```sh
docker-compose run --rm --no-deps supervisor python3 test_supervisor_pg.py
```

## Signal audit and AI scheduling comparison

The **Signal audit & faster AI test** panel separates entry gates from AI advice
availability. Each valid quote records bid/ask/depth/funding, raw deterministic
signal, position before/after, selected decision, policy version, AI request ID,
input/request/completion timestamps, advice age, and advice state. Main-account
observations commit atomically with the account/fill update. Request records
include the measured response/queue time, trigger, parsed action, validity, and
reported input/cached/output tokens. Request logging occurs after publishing
advice; network inference remains outside the trading decision loop.

The audit distinguishes open positions, cooldown/risk/size gates, absent or
expired advice, AI holds/low confidence, deterministic priority, and aligned AI
advice. Counts are quote observations, not independent missed trades. The audit
does **not** invent a profitable alternative for a rejected signal. The CSV
exports the latest 1,000 main-account observations; the dashboard groups the
last fifteen minutes. Historical quotes/advice from before instrumentation are
not reconstructed. Audit tables are append-only under the service roles; plan
database storage/archival separately from core account history.

`schedule-experiment` runs two separate paper portfolios in a separate process
using the same sequence of Kraken quotes, instrument constraints, fixed policy,
fees, slippage, funding, and risk limits. Both start flat with equal balances and
empty skill memory. Neither can write the main account, main fills, raw engine
state, or policy control. Its two asynchronous AI workers use:

- **Baseline:** the existing fifteen-second request interval.
- **Event schedule:** request on a pulse/recoil change of 0.35, pressure change
  of 0.40, sufficiently strong pulse reversal, or becoming flat. Minimum five
  seconds between requests; at most eight starts in any rolling sixty seconds;
  fifteen-second fallback subject to that cap; one request in flight per worker.

The predetermined stop is thirty completed trades in **both** lanes, two hours
of entry sampling, a $5 equity loss in either lane, $2 combined estimated API
cost, 1,000 combined requests, or three API failures. Budget checks are periodic,
so in-flight requests can slightly exceed request/cost thresholds. At the stop,
new entries and new AI input submissions cease; existing deterministic exit
rules close remaining positions. No forced fill or fictional close is inserted.
Loss and API budgets are experimental bounds, not guaranteed maximum losses
during gaps or position unwinding. A quote outage or process interruption marks
the run interrupted and ineligible; restarting does not silently erase/retry it.
After completion the service idles without launching repeated paid experiments.

The dashboard compares closed net P&L, estimated API cost, combined net return,
drawdown, AI-owned entries, advice age, response latency, and stale/unavailable
observations. API estimates use returned usage and the checked
[OpenAI GPT-4.1 mini standard rates](https://developers.openai.com/api/docs/models/gpt-4.1-mini):
$0.40 input, $0.10 cached input, $1.60 output per million tokens (checked
2026-12-20). These are estimates, not billing reconciliation. Unknown model/usage
is explicitly unpriced and cannot qualify a schedule for promotion.

A completed comparison can propose a **versioned main-paper trial**, through the
existing reviewer limits and rollback mechanism, only when:

- Both lanes have at least twenty closed trades and twenty AI requests, remain
  flat, share complete quote coverage, and reconcile fills, balances, and request
  records with no missing API cost information or failed requests.
- Event triggers actually fired and mean advice age improved by at least 10%.
- Event net P&L is positive after trading and estimated API costs, improves net
  return per entry notional by more than two basis points, clears the approximate
  mean-minus-two-standard-errors buffer, and adds no more than $0.05 drawdown.
- The main account still uses the tested parent policy, risk settings, execution
  assumptions, model, and timing parameters. Changed settings require a new test.

The language model cannot turn `ai_event_driven` on by itself. A passing paired
report creates a single-setting trial; ordinary policy changes cannot bypass
this gate. Main-paper schedule-trial retention also subtracts recorded API cost
and refuses retention with incomplete costs. Model sampling, adaptive size
memory, and different portfolio paths mean this comparison is **not a pure
latency causal test or proof of future profitability**.

After deploying the engine schema, provision permissions and start the services:

```sh
python3 dashboard/provision.py
docker-compose up -d dashboard supervisor schedule-experiment
```

To explicitly run a new comparison after one has finished or been interrupted:

```sh
docker-compose stop schedule-experiment
docker-compose run --rm --no-deps schedule-experiment --new
```

Stopping the experiment affects only its shadow portfolios. To stop the main
schedule trial and restore original settings, use the baseline-restore procedure
above. Legacy policy versions default to the original fixed interval.

## Architecture

- Skills: compiled pulse, recoil, and exploration policies; `skills/ai.md` supplies
  instructions for the asynchronous AI worker.
- Tools: public market data, validated AI advice, simulated execution, and reports.
- Knowledge: `knowledge/policy.json` supplies indicator parameters and
  `knowledge/market.md` describes data and fill assumptions.
- Memory: PostgreSQL stores the running account; SQLite supports isolated tests
  and replay. Each database permits one engine writer.

The AI worker runs outside the decision loop. Its failure does not stop the
independently enabled deterministic agent. Entry proposals pass liquidity,
spread, margin, and loss checks. Exploration targets paper activity when those
checks permit it; it does not guarantee entries or profitability.

## Validation and measurement

The Docker build runs `make test` and `make sanitize`. Native builds additionally
require development packages for libcurl, json-c, SQLite, libpq, and libwebsockets,
plus a C compiler, make, pkg-config, and Python 3 for CLI tests.

```sh
docker-compose exec -T system /app/build/perp replay --ai off --steps 120
docker-compose exec -T system /app/build/perp bench --ai off
```

Replay uses an in-memory database unless explicitly overridden. The benchmark
measures only `engine_step`; it excludes market-data transit, parsing, AI,
persistence, logging, and scheduling. WebSocket ticker updates occur on trade
events; REST is retained for instrument metadata and periodic funding reference.
Paper fills model spread, fees, slippage, and approximate funding, but not queue
position, partial exits, or exchange liquidation.

## Deterministic diagnosis and quality indicators

The dashboard's **Deterministic loss diagnosis** separates execution-price gross
P&L, both fees, funding, skill results and timed exits in the latest review window.
The reviewer consumes the same reconciled evidence. Historical execution costs
are already embedded in gross P&L and are not deducted twice.

The optional `deterministic_cost_gate` combines **cost coverage**, **price
confirmation**, and **book support**. Exact formulas and entry decisions are in
[`skills/deterministic.md`](skills/deterministic.md). These observed indicators
are hypotheses; they do not forecast profit. Each tick records their values and
the rejected/passed condition. Legacy policies retain their previous behavior.

Read-only audit and replay tools:

```sh
docker-compose run --rm --no-deps -T dashboard python3 -m supervisor.diagnose > /tmp/deterministic-audit.json
python3 tools/replay_deterministic.py /tmp/deterministic-audit.json > /tmp/deterministic-replay.json
```

The replay uses the actual C engine in isolated containers with networking off,
no API credentials, and temporary SQLite accounts. It compares the fixed hypothesis
on the full quote interval and two chronological halves without searching for
parameters. Both lanes start flat with empty skill memory, AI disabled and the
same fixed policy. It does not reproduce the original mixed-agent account.
Open ending positions remain marked to market. Old audit rows without market
status fields are explicitly counted as inferred; invalid or long-gap windows
are rejected. The JSON report fingerprints the input and does not claim profit
validation from retrospective loss avoidance.

A requested operator trial uses the existing versioned, flat-application,
loss-budget and rollback controls. Stop the reviewer first so its writer lock
cannot race the request; replace `N` with the current applied policy version:

```sh
docker-compose stop supervisor
docker-compose run --rm --no-deps supervisor python3 -m supervisor.control trial-deterministic-cost-gate --expected-version N
docker-compose up -d --no-deps supervisor
```

This operator command records any superseded trial, changes one policy switch,
preserves all account history and risk budgets, and starts a new paper trial.
It rejects stale/unhealthy data, pending policy requests, or fewer than twenty
recent deterministic trades with an aggregate loss. Retention additionally
requires at least twenty deterministic trades with positive net returns and an
uncertainty buffer; AI-only profits or no trading cannot validate the indicators.
The three fixed internal thresholds are not exposed for autonomous optimization.
