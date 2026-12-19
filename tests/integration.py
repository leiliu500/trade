#!/usr/bin/env python3
"""Isolated Docker/PostgreSQL lifecycle and failure integration test; leaves the main stack untouched."""
import json
import os
from pathlib import Path
import subprocess
import time

root = Path(__file__).resolve().parent.parent
tag = f'pulse-test-{os.getpid()}'
network, postgres = tag+'-net', tag+'-db'
containers = []

def docker(*args, check=True):
    return subprocess.run(['docker', *args], capture_output=True, text=True, check=check, timeout=60)

def sql(query):
    return docker('exec', postgres, 'psql', '-U', 'pulse', '-d', 'pulse', '-Atc', query).stdout.strip()

def wait_db():
    for _ in range(50):
        if docker('exec', postgres, 'pg_isready', '-U', 'pulse', '-d', 'pulse', check=False).returncode == 0:
            return
        time.sleep(.3)
    raise AssertionError('test PostgreSQL failed to become ready')

def trader(suffix, seconds):
    name = tag+'-'+suffix
    docker('run', '-d', '--name', name, '--network', network,
           '-e', f'DATABASE_URL=postgresql://pulse:test-only@{postgres}:5432/pulse?connect_timeout=3&tcp_user_timeout=3000',
           '-e', 'WARMUP_SECONDS=10', '-e', 'MAX_HOLD_SECONDS=5', '-e', 'TAKER_FEE_BPS=1',
           '-v', f'{root}/db:/app/db:ro', 'kraken-pulse-build', './build/cryptod', '--demo', '--no-http', '--seconds', str(seconds))
    containers.append(name)
    return name

try:
    docker('network', 'create', network)
    docker('run', '-d', '--name', postgres, '--network', network,
           '-e', 'POSTGRES_USER=pulse', '-e', 'POSTGRES_PASSWORD=test-only', '-e', 'POSTGRES_DB=pulse', 'postgres:16-bookworm')
    containers.append(postgres)
    wait_db()
    first = trader('normal', 19)
    assert docker('wait', first).stdout.strip() == '0', docker('logs', first).stdout
    state = json.loads(sql('SELECT latest FROM sessions WHERE id=1'))
    assert state['fills_count'] >= 4 and state['closed_trades'] >= 2, state
    assert state['fees'] > 0
    assert int(sql('SELECT count(*) FROM fills WHERE session_id=1')) == state['fills_count']
    assert int(sql('SELECT count(*) FROM events WHERE session_id=1')) == state['events'][-1]['seq']
    assert sql('SELECT status FROM sessions WHERE id=1') == 'stopped'
    assert sql('SELECT count(*) FROM samples WHERE session_id=1') != '0'
    broken = trader('failure', 30)
    for _ in range(30):
        if sql('SELECT count(*) FROM samples WHERE session_id=2') != '0':
            break
        time.sleep(.2)
    else:
        raise AssertionError('second session failed to write')
    docker('stop', '-t', '1', postgres)
    assert docker('wait', broken).stdout.strip() == '1', 'engine did not fail closed after database loss'
    docker('start', postgres)
    wait_db()
    recovered = trader('recovery', 3)
    assert docker('wait', recovered).stdout.strip() == '0'
    assert sql('SELECT status FROM sessions WHERE id=2') == 'interrupted'
    assert sql('SELECT status FROM sessions WHERE id=3') == 'stopped'
    assert int(sql('SELECT count(*) FROM fills WHERE session_id=1')) == state['fills_count']
    print('PASS: paper fills persisted, complete audit sequence, clean shutdown, database-loss stop, interrupted-session recovery, retained history')
finally:
    for name in reversed(containers):
        docker('rm', '-f', '-v', name, check=False)
    docker('network', 'rm', network, check=False)
