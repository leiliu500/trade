#!/usr/bin/env python3
"""Run against a compiled C binary; no exchange data or profit claims."""
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile

binary = sys.argv[1] if len(sys.argv) > 1 else './build/cryptod'
root = Path(__file__).resolve().parent.parent

def run(path, env=None):
    return subprocess.run([binary, '--replay', str(path)], env={**os.environ, **(env or {})}, capture_output=True, text=True)

with tempfile.TemporaryDirectory() as d:
    path = Path(d) / 'ticks.csv'
    with path.open('w') as out:
        subprocess.run([sys.executable, str(root/'scripts/make_fixture.py')], stdout=out, check=True)
    r = run(path)
    assert r.returncode == 0, r.stderr
    s = json.loads(r.stdout)
    assert s['fills_count'] > 0 and s['closed_trades'] > 0, s
    assert s['fees'] > 0 and s['cash'] >= 0
    assert math.isclose(s['net_pnl'], s['realized_pnl'] + s['unrealized_pnl'], abs_tol=1e-8)
    # Changing data after the prefix cannot affect the same prefix replay.
    rows = path.read_text().splitlines()
    prefix = Path(d) / 'prefix.csv'
    prefix.write_text('\n'.join(rows[:1201])+'\n')
    prefix_state = json.loads(run(prefix).stdout)
    cutoff = prefix_state['timestamp']
    full_early_fills = [f for f in s['fills'] if f['timestamp'] <= cutoff]
    assert full_early_fills == prefix_state['fills'], 'future data changed earlier fills'
    # High cost flat data must not be forced into trading.
    with path.open('w') as out:
        subprocess.run([sys.executable, str(root/'scripts/make_fixture.py'), '--scenario', 'flat'], stdout=out, check=True)
    flat = json.loads(run(path).stdout)
    assert flat['fills_count'] == 0 and flat['equity'] == flat['initial_capital']
    path.write_text('1700000001000,BTC/USD,100,101,2,2,1,0\n1700000000000,BTC/USD,100,101,2,2,1,0\n')
    assert run(path).returncode != 0
    assert run(path, {'TAKER_FEE_BPS':'nan'}).returncode != 0
    print('PASS: replay fills, fees, equity identity, prefix causality, no forced trades, invalid input')
    print(f'Synthetic trend only: {s["closed_trades"]} closed trades, ${s["fees"]:.2f} fees. Not market evidence.')
