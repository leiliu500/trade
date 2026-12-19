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
CREATE TABLE IF NOT EXISTS volatility (
    run bigint NOT NULL REFERENCES runs,
    ms bigint NOT NULL,
    snapshot jsonb NOT NULL,
    PRIMARY KEY (run,ms)
);
CREATE INDEX IF NOT EXISTS observations_age ON observations(ms);
CREATE INDEX IF NOT EXISTS volatility_age ON volatility(ms);
