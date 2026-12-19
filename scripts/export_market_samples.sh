#!/bin/sh
# Read-only, reproducible cutoff. The result contains public quotes and session settings only.
set -eu
cutoff=${1:?Usage: export_market_samples.sh cutoff_epoch_ms output.ndjson}
output=${2:?Usage: export_market_samples.sh cutoff_epoch_ms output.ndjson}
case "$cutoff" in ''|*[!0-9]*) echo 'cutoff must be an integer epoch in milliseconds' >&2; exit 2;; esac
docker-compose exec -T postgres psql -U pulse -d pulse -At -c "SELECT jsonb_build_object('session_id',s.session_id,'timestamp',s.ts_ms,'markets',s.markets,'config',r.config) FROM samples s JOIN sessions r ON r.id=s.session_id WHERE r.mode='kraken' AND s.ts_ms <= $cutoff ORDER BY s.ts_ms,s.session_id" > "$output"
