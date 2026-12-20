\pset pager off
SELECT run,to_timestamp(ms/1000.0) AS updated,state->>'fills' AS fills,
       state->>'closed' AS closed,state->>'pnl' AS net_usd,state->>'fees' AS fees
FROM manual_accounts ORDER BY run DESC LIMIT 10;
SELECT run,request_id,symbol,action,usd,status,reason,
       to_timestamp(received_ms/1000.0) AS received,
       to_timestamp(processed_ms/1000.0) AS processed
FROM manual_commands ORDER BY received_ms DESC LIMIT 30;
SELECT run,sequence,detail->>'symbol' AS symbol,detail->>'kind' AS event,
       detail->>'request_id' AS request_id,detail->>'units' AS units,
       detail->>'price' AS price,detail->>'fee' AS fee,detail->>'pnl' AS pnl
FROM manual_journal ORDER BY run DESC,sequence DESC LIMIT 30;
