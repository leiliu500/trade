\set ON_ERROR_STOP on
BEGIN TRANSACTION ISOLATION LEVEL REPEATABLE READ READ ONLY;
\if :{?audit_run}
\else
SELECT id AS audit_run FROM runs ORDER BY id DESC LIMIT 1 \gset
\endif
\echo 'Live benchmark funnel: repeated event evaluations, actual orders, actual fills'
SELECT engine,m->>'asset' AS asset,m->>'coordinator_status' AS research_status,
       m->>'gate' AS current_gate,m->'research'->>'rows' AS collected_rows,
       m->'research'->>'required' AS required_rows,m->'opportunity_funnel' AS live_funnel
FROM benchmark_accounts CROSS JOIN LATERAL jsonb_array_elements(state->'markets') m
WHERE run=:audit_run ORDER BY engine,asset;

\echo 'Latest training checkpoints: aggregated candidate-frame evaluations, not unique opportunities'
SELECT DISTINCT ON(engine,symbol) engine,symbol,through_ms,result->>'fitted' AS training_rows,
       result->>'evaluated' AS evaluated,result->>'reason' AS reason,result->'search' AS search
FROM coordinator_trials WHERE run=:audit_run ORDER BY engine,symbol,through_ms DESC,id DESC;

\echo 'Every requested candidate in the latest checkpoint; skipped and invalid replays remain visible'
WITH latest AS (
  SELECT DISTINCT ON(engine,symbol) engine,symbol,result FROM coordinator_trials
  WHERE run=:audit_run ORDER BY engine,symbol,through_ms DESC,id DESC
)
SELECT engine,symbol,c->>'candidate_id' AS candidate_id,c->>'hold_s' AS hold_s,
       c->>'labels' AS fitting_labels,c->>'status' AS status,
       c->'training'->'funnel'->>'usable_inputs' AS usable,
       c->'training'->'funnel'->>'predictions_above_costs' AS above_costs,
       c->'training'->'funnel'->>'entry_signals' AS signal_checks,
       c->'training'->'funnel'->>'entries_queued' AS queued,
       c->'training'->'funnel'->>'entry_fills' AS fills,
       c->'training'->>'trades' AS closed,c->'training'->>'net_usd' AS training_net,
       c->'training'->'funnel'->>'top_blocker' AS primary_blocker,
       c->'training'->>'invalid_reason' AS invalid_reason,
       c->'training'->'funnel'->'cancellation_reasons' AS cancellations,
       c->'training'->'funnel'->'rejection_reasons' AS rejections
FROM latest CROSS JOIN LATERAL jsonb_array_elements(result->'candidate_audit') c
ORDER BY engine,symbol,(c->>'candidate_id')::int;

\echo 'Counter reconciliation (all checks should be true)'
WITH latest AS (
  SELECT DISTINCT ON(engine,symbol) engine,symbol,result FROM coordinator_trials
  WHERE run=:audit_run ORDER BY engine,symbol,through_ms DESC,id DESC
)
SELECT engine,symbol,
       jsonb_array_length(result->'candidate_audit')=(result->'search'->>'requested')::int AS requested_match,
       (SELECT count(*) FROM jsonb_array_elements(result->'candidate_audit') c
        WHERE (c->>'evaluated')::boolean)=(result->'search'->>'evaluated')::int AS evaluated_match,
       (SELECT COALESCE(sum((c->'training'->'funnel'->>'entry_fills')::bigint),0)
        FROM jsonb_array_elements(result->'candidate_audit') c)=
        (result->'search'->'funnel'->>'entry_fills')::bigint AS fills_match,
       (SELECT COALESCE(sum((b->>'count')::bigint),0)
        FROM jsonb_array_elements(result->'search'->'funnel'->'blockers') b)+
        (result->'search'->'funnel'->>'entry_ready_checks')::bigint=
        (result->'search'->'funnel'->>'evaluations')::bigint AS reasons_match
FROM latest ORDER BY engine,symbol;
COMMIT;
