#!/bin/sh
set -eu
task_tmp=$(mktemp -d /tmp/perplab-cli-XXXXXX)
trap 'rm -rf "$task_tmp"' EXIT HUP INT TERM
./build/perp replay --quiet --steps 120 --db "$task_tmp/replay.db" > "$task_tmp/replay.out"
./build/perp report --db "$task_tmp/replay.db" > "$task_tmp/report.out"
./build/perp replay --quiet --steps 30 --deterministic off --ai off > "$task_tmp/disabled.out"
python3 - "$task_tmp" <<'PY'
import json, pathlib, sys
p = pathlib.Path(sys.argv[1])
def summary(name):
    return json.loads((p / name).read_text().splitlines()[-1])
assert summary('replay.out')['entries'] > 0
assert summary('replay.out')['exits'] > 0
assert summary('disabled.out')['entries'] == 0
assert 'kind=open' in (p / 'report.out').read_text()
base = json.loads(pathlib.Path('config/paper.json').read_text())
for name, value in [('unknown', {'mystery': 1}), ('invalid', {'fee_bps': '5'}), ('spot', {'symbol': 'BTCUSD'})]:
    (p / (name + '.json')).write_text(json.dumps(base | value))
PY
for name in unknown invalid spot; do
    if ./build/perp replay --config "$task_tmp/$name.json" > /dev/null 2>&1; then
        echo "unexpected accepted config: $name" >&2
        exit 1
    fi
done
if ./build/perp replay --ai on > /dev/null 2>&1; then exit 1; fi
if ./build/perp live > /dev/null 2>&1; then exit 1; fi
if ./build/perp replay --steps nonsense > /dev/null 2>&1; then exit 1; fi
echo 'PASS CLI replay, disabled agents, report, invalid config, no live mode'
