\set ON_ERROR_STOP on
BEGIN TRANSACTION ISOLATION LEVEL REPEATABLE READ READ ONLY;
\if :{?audit_run}
\else
SELECT id AS audit_run FROM runs ORDER BY id DESC LIMIT 1 \gset
\endif

\echo 'Run and account (fills are executions; market trades are incoming feed messages)'
SELECT id, started, ended, status, snapshot->>'online' AS online,
       snapshot->>'halted' AS halted, snapshot->>'fills' AS fills,
       snapshot->>'closed' AS roundtrips, snapshot->>'pnl' AS net_usd
FROM runs WHERE id = :audit_run;

\echo 'Reference baseline decisions (research benchmark decisions appear below)'
SELECT m->>'asset' AS asset, m->>'adaptive' AS learned_active,
       m->>'gate' AS current_gate, m->>'units' AS position,
       m->>'order' AS pending_order, m->>'recent_net_bp' AS recent_probe_bp,
       m->'research'->>'rows' AS current_batch_rows,
       m->'last_trial'->>'approved' AS last_approved,
       m->'last_trial'->>'reason' AS last_review,
       m->'decision' AS decision
FROM runs CROSS JOIN LATERAL jsonb_array_elements(snapshot->'markets') m
WHERE id = :audit_run;

\echo 'Legacy completed research batches (previews excluded)'
SELECT symbol, to_timestamp(through_ms/1000.0) AS through,
       result->>'approved' AS approved, result->>'reason' AS reason,
       result->'training' AS training, result->'validation' AS validation
FROM research_trials WHERE run = :audit_run AND (result->>'tested')::bigint > 0
ORDER BY through_ms, symbol;

\echo 'Orders, actual fills, and promotion events from the durable journal'
SELECT detail->>'symbol' AS symbol, detail->>'kind' AS kind, count(*) AS events
FROM journal WHERE run = :audit_run AND detail->>'kind' IN
 ('Long queued','Short queued','Cancelled','Rejected','Open long','Open short',
  'Close long','Close short','Model adopted','Model rejected')
GROUP BY 1,2 ORDER BY 1,2;

\echo 'Sampled base-setup rejection reasons (not all decision evaluations)'
SELECT detail->>'symbol' AS symbol, detail->>'note' AS reason, count(*) AS samples
FROM journal WHERE run = :audit_run AND detail->>'kind' = 'Filtered'
GROUP BY 1,2 ORDER BY 1,3 DESC;

\echo 'All sampled account gates (observations are not uniformly spaced)'
SELECT m->>'asset' AS asset, m->>'gate' AS gate, count(*) AS samples
FROM observations CROSS JOIN LATERAL jsonb_array_elements(state->'markets') m
WHERE run = :audit_run GROUP BY 1,2 ORDER BY 1,3 DESC;

\echo 'Positive-projection diagnostic outcomes (hypothetical, not fills)'
SELECT detail->>'symbol' AS symbol, count(*) AS completed,
       count(*) FILTER (WHERE (detail->>'return_bp')::float8 > 0) AS positive,
       round(avg((detail->>'return_bp')::numeric),2) AS average_net_bp
FROM journal WHERE run = :audit_run AND detail->>'kind' = 'Forecast'
  AND (detail->'signal'->>'net_bp')::float8 > 0
GROUP BY 1 ORDER BY 1;

\echo 'Independent research benchmark accounts'
SELECT engine,state->>'pnl' AS net_usd,state->>'fills' AS fills,
       state->>'closed' AS closed,state->>'drawdown_pct' AS drawdown_pct,
       state->>'halted' AS halted
FROM benchmark_accounts WHERE run=:audit_run ORDER BY engine;

\echo 'Research benchmark BTC and ETH decisions'
SELECT engine,m->>'asset' AS asset,m->>'adaptive' AS learned_active,
       m->>'gate' AS current_gate,m->>'units' AS position,
       m->>'coordinator_status' AS coordinator_status,m->'decision' AS decision
FROM benchmark_accounts CROSS JOIN LATERAL jsonb_array_elements(state->'markets') m
WHERE run=:audit_run ORDER BY engine,asset;

\echo 'Latest coordinator experiments, including previews and unavailable trials'
SELECT DISTINCT ON(engine,symbol) engine,symbol,result->>'evaluated' AS evaluated,
       result->>'fitted' AS training_rows,result->>'candidates' AS candidates,
       result->>'candidate_id' AS leader,result->>'approved' AS approved,
       result->>'reason' AS reason,result->'training' AS training
FROM coordinator_trials WHERE run=:audit_run ORDER BY engine,symbol,through_ms DESC,id DESC;

\echo 'Benchmark orders, fills and promotions'
SELECT engine,detail->>'symbol' AS symbol,detail->>'kind' AS kind,count(*) AS events
FROM benchmark_journal WHERE run=:audit_run GROUP BY 1,2,3 ORDER BY 1,2,3;

\echo 'LLM API usage (deterministic coordinator never calls the API)'
SELECT symbol,status,count(*) AS calls,sum(input_tokens) AS input_tokens,
       sum(cached_tokens) AS cached_tokens,sum(output_tokens) AS output_tokens,
       sum(estimated_usd) AS estimated_usd,
       count(*) FILTER(WHERE estimated_usd IS NULL) AS unpriced_calls
FROM agent_calls WHERE run=:audit_run GROUP BY symbol,status ORDER BY symbol,status;
COMMIT;
