CREATE TABLE IF NOT EXISTS sessions (
    id BIGSERIAL PRIMARY KEY,
    started_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    ended_at TIMESTAMPTZ,
    mode TEXT NOT NULL,
    status TEXT NOT NULL DEFAULT 'running',
    config JSONB NOT NULL,
    latest JSONB NOT NULL DEFAULT '{}'
);
CREATE TABLE IF NOT EXISTS samples (
    session_id BIGINT NOT NULL REFERENCES sessions(id),
    ts_ms BIGINT NOT NULL,
    equity DOUBLE PRECISION NOT NULL,
    realized DOUBLE PRECISION NOT NULL,
    drawdown DOUBLE PRECISION NOT NULL,
    markets JSONB NOT NULL,
    PRIMARY KEY(session_id, ts_ms)
);
CREATE TABLE IF NOT EXISTS fills (
    session_id BIGINT NOT NULL REFERENCES sessions(id),
    seq BIGINT NOT NULL,
    ts_ms BIGINT NOT NULL,
    detail JSONB NOT NULL,
    PRIMARY KEY(session_id, seq)
);
CREATE TABLE IF NOT EXISTS events (
    session_id BIGINT NOT NULL REFERENCES sessions(id),
    seq BIGINT NOT NULL,
    ts_ms BIGINT NOT NULL,
    detail JSONB NOT NULL,
    PRIMARY KEY(session_id, seq)
);
CREATE INDEX IF NOT EXISTS sessions_started ON sessions(started_at DESC);
