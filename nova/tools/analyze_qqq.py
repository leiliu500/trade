"""Audit QQQ entry-rule cohorts against a frozen state and full QQQ event export.

Usage: python3 nova/tools/analyze_qqq.py state.json qqq-events.jsonl output.json
Descriptive accounting only; no counterfactual trades or profitability forecast.
"""
import collections
import datetime as dt
import json
import math
import sys


def analyze(state, events):
    assert state['ledger'] == 'nova_perp_v2'
    watermark = max(v['seq'] for v in state['events'])
    events = sorted((v for v in events if v['group'] == 4 and v['seq'] <= watermark), key=lambda v: v['seq'])
    assert len({v['seq'] for v in events}) == len(events), 'Duplicate events'
    entries, opened, trades = {}, {}, []
    for event in events:
        if event['kind'] == 'entry':
            assert not opened, 'Overlapping QQQ positions'
            entries[event['seq']] = event
            opened[event['seq']] = event
        elif event['kind'] == 'exit':
            seq = event['decision']['entry_seq']
            entry = opened.pop(seq)
            assert all(entry[k] == event[k] for k in ('symbol', 'agent', 'side', 'qty'))
            gross = (event['price'] - entry['price']) * entry['qty'] * 100 * entry['side']
            fees = entry['fee'] + event['fee']
            assert math.isclose(gross - fees - event['funding'], event['net'], abs_tol=1e-8)
            trades.append({'entry_seq': seq, 'exit_seq': event['seq'], 'entry_rule': entry['reason'],
                           'agent': entry['agent'], 'symbol': entry['symbol'], 'net': event['net'],
                           'gross': gross, 'fees': fees, 'funding': event['funding'], 'reason': event['reason'],
                           'hold_seconds': (event['at_ms'] - entry['at_ms']) / 1000,
                           'entry_features': entry['decision']['entry_features'],
                           'mfe_net_bps': event['decision']['mfe_net_bps'],
                           'mae_net_bps': event['decision']['mae_net_bps']})
    for agent in range(2):
        rows = [t for t in trades if t['agent'] == agent]
        stats = state['groups'][4]['performance'][agent]
        assert len(rows) == stats['closed'] and sum(t['net'] > 0 for t in rows) == stats['wins']
        for key in ('net', 'gross', 'funding'):
            assert math.isclose(sum(t[key] for t in rows), stats[key], abs_tol=1e-8)
        fees = sum(t['fees'] for t in rows) + sum(t['fee'] for t in opened.values() if t['agent'] == agent)
        assert math.isclose(fees, stats['fees'], abs_tol=1e-8)
    cohorts = []
    for rule in sorted({entry['reason'] for entry in entries.values()}):
        rows = [t for t in trades if t['entry_rule'] == rule]
        gains = sum(max(0, t['net']) for t in rows)
        losses = sum(max(0, -t['net']) for t in rows)
        cohorts.append({'entry_rule': rule, 'closed': len(rows), 'wins': sum(t['net'] > 0 for t in rows),
                        'net': sum(t['net'] for t in rows), 'fees': sum(t['fees'] for t in rows),
                        'mean_net': sum(t['net'] for t in rows) / len(rows) if rows else None,
                        'profit_factor': gains / losses if losses else None,
                        'exit_reasons': dict(collections.Counter(t['reason'] for t in rows))})
    positions = [p for p in state['positions'] if p['group'] == 4 and p['qty'] > 0]
    assert len(positions) == len(opened)
    open_results = []
    for position in positions:
        entry = opened[position['decision']['entry_seq']]
        assert entry['symbol'] == position['symbol'] and entry['qty'] == position['qty']
        open_results.append({'entry_rule': entry['reason'], 'entry_seq': entry['seq'],
                             'symbol': entry['symbol'], 'unrealized_net': position['unrealized']})
    return {'as_of_utc': dt.datetime.fromtimestamp(state['now_ms'] / 1000, dt.timezone.utc).isoformat(),
            'watermark': watermark, 'reconciled': True, 'cohorts': cohorts,
            'open_positions': open_results, 'trades': trades,
            'limitations': ['Descriptive paper outcomes; small dependent samples and no randomized comparison.',
                            'Closed results exclude open-position P&L, AI costs and hosting.',
                            'Indicative quotes do not establish executable profits.',
                            'No alternative entry or exit performance is inferred.']}


if __name__ == '__main__':
    with open(sys.argv[1]) as source:
        state = json.load(source)
    with open(sys.argv[2]) as source:
        events = [json.loads(line) for line in source if line.strip()]
    result = analyze(state, events)
    with open(sys.argv[3], 'w') as output:
        json.dump(result, output, indent=2, allow_nan=False)
        output.write('\n')
    print(json.dumps({k: result[k] for k in ('as_of_utc', 'reconciled', 'cohorts', 'open_positions')}, indent=2))
