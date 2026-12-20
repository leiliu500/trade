CREATE TABLE IF NOT EXISTS runs (
    id bigint GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    started timestamptz NOT NULL DEFAULT now(),
    ended timestamptz,
    status text NOT NULL DEFAULT 'running',
    snapshot jsonb
);
CREATE TABLE IF NOT EXISTS journal (
    run bigint NOT NULL REFERENCES runs,
    sequence bigint NOT NULL,
    ms bigint NOT NULL,
    detail jsonb NOT NULL,
    PRIMARY KEY (run,sequence)
);
CREATE TABLE IF NOT EXISTS observations (
    run bigint NOT NULL REFERENCES runs,
    ms bigint NOT NULL,
    equity double precision NOT NULL,
    state jsonb NOT NULL,
    PRIMARY KEY (run,ms)
);
CREATE INDEX IF NOT EXISTS observations_age ON observations(ms);

CREATE TABLE IF NOT EXISTS research_frames (
    run bigint NOT NULL REFERENCES runs,
    symbol text NOT NULL,
    ms bigint NOT NULL,
    frame jsonb NOT NULL,
    PRIMARY KEY (run,symbol,ms)
);
CREATE INDEX IF NOT EXISTS frame_age ON research_frames(ms);
CREATE INDEX IF NOT EXISTS frame_symbol_time ON research_frames(symbol,ms,run);
CREATE TABLE IF NOT EXISTS research_trials (
    run bigint NOT NULL REFERENCES runs,
    symbol text NOT NULL,
    through_ms bigint NOT NULL,
    result jsonb NOT NULL,
    PRIMARY KEY (run,symbol,through_ms)
);

CREATE TABLE IF NOT EXISTS research_control (
    id integer PRIMARY KEY CHECK(id=1),
    revision bigint NOT NULL DEFAULT 1,
    deterministic_enabled boolean NOT NULL DEFAULT true,
    llm_enabled boolean NOT NULL DEFAULT true,
    model text NOT NULL DEFAULT 'gpt-6.1-terra',
    input_usd_per_million double precision NOT NULL DEFAULT 1,
    cached_usd_per_million double precision NOT NULL DEFAULT 0.05,
    output_usd_per_million double precision NOT NULL DEFAULT 5,
    max_calls_per_day integer NOT NULL DEFAULT 48,
    updated timestamptz NOT NULL DEFAULT now()
);
INSERT INTO research_control(id) VALUES(1) ON CONFLICT DO NOTHING;
CREATE TABLE IF NOT EXISTS research_control_audit (
    id bigint GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    at timestamptz NOT NULL DEFAULT now(), change jsonb NOT NULL
);
CREATE TABLE IF NOT EXISTS coordinator_trials (
    id bigint GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    run bigint NOT NULL REFERENCES runs, engine text NOT NULL,
    symbol text NOT NULL, first_ms bigint NOT NULL, through_ms bigint NOT NULL,
    revision bigint NOT NULL, context jsonb NOT NULL, result jsonb NOT NULL,
    UNIQUE(run,engine,symbol,through_ms,revision)
);
CREATE INDEX IF NOT EXISTS coordinator_memory ON coordinator_trials(engine,symbol,through_ms);
CREATE TABLE IF NOT EXISTS coordinator_windows (
    symbol text NOT NULL, through_ms bigint NOT NULL, context jsonb NOT NULL,
    PRIMARY KEY(symbol,through_ms)
);
CREATE TABLE IF NOT EXISTS agent_calls (
    id bigint GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    run bigint NOT NULL REFERENCES runs, symbol text NOT NULL,
    at timestamptz NOT NULL DEFAULT now(), model text NOT NULL,
    status text NOT NULL, input_tokens bigint NOT NULL DEFAULT 0,
    cached_tokens bigint NOT NULL DEFAULT 0, output_tokens bigint NOT NULL DEFAULT 0,
    estimated_usd double precision, detail jsonb NOT NULL DEFAULT '{}'
);
CREATE TABLE IF NOT EXISTS benchmark_accounts (
    run bigint NOT NULL REFERENCES runs, engine text NOT NULL,
    ms bigint NOT NULL, state jsonb NOT NULL, PRIMARY KEY(run,engine)
);
CREATE TABLE IF NOT EXISTS benchmark_journal (
    run bigint NOT NULL REFERENCES runs, engine text NOT NULL,
    sequence bigint NOT NULL, ms bigint NOT NULL, detail jsonb NOT NULL,
    PRIMARY KEY(run,engine,sequence)
);
CREATE TABLE IF NOT EXISTS manual_accounts (
    run bigint PRIMARY KEY REFERENCES runs, ms bigint NOT NULL, state jsonb NOT NULL
);
CREATE TABLE IF NOT EXISTS manual_journal (
    run bigint NOT NULL REFERENCES runs, sequence bigint NOT NULL, ms bigint NOT NULL,
    detail jsonb NOT NULL, PRIMARY KEY(run,sequence)
);
CREATE TABLE IF NOT EXISTS manual_commands (
    run bigint NOT NULL REFERENCES runs, request_id text NOT NULL,
    symbol text NOT NULL, action text NOT NULL, usd double precision NOT NULL,
    quote_ms bigint NOT NULL, received_ms bigint NOT NULL, processed_ms bigint,
    status text NOT NULL DEFAULT 'received', reason text NOT NULL DEFAULT '',
    PRIMARY KEY(run,request_id)
);

CREATE TABLE IF NOT EXISTS qualification_versions (
    version integer PRIMARY KEY, activated_ms bigint NOT NULL
);
CREATE TABLE IF NOT EXISTS active_research_models (
    engine text NOT NULL, symbol text NOT NULL, context jsonb NOT NULL,
    state jsonb NOT NULL, PRIMARY KEY(engine,symbol)
);
CREATE TABLE IF NOT EXISTS model_reviews (
    run bigint NOT NULL REFERENCES runs, engine text NOT NULL, symbol text NOT NULL,
    tested_ms bigint NOT NULL, context jsonb NOT NULL, state jsonb NOT NULL,
    PRIMARY KEY(engine,symbol,tested_ms)
);
