"""Reconcile two dashboard snapshots while trading continues across a restart."""
import json
import math
import sys

with open(sys.argv[1]) as f:
    before = json.load(f)
with open(sys.argv[2]) as f:
    after = json.load(f)
assert before.get('ledger') == after.get('ledger'), 'Cannot mix spot and futures ledgers'
perps = before.get('ledger') == 'nova_perp_v2'
watermark = max((v['seq'] for v in before['events']), default=0)
new_events = sorted((v for v in after['events'] if v['seq'] > watermark), key=lambda v: v['seq'])
if new_events:
    assert new_events[0]['seq'] == watermark + 1, 'Snapshot event window has a gap'
cash = before['cash']
entry_fees = {(p['symbol'], p['agent']): p.get('entry_fee', 0) for p in before['positions'] if p['qty']}
for event in new_events:
    mult = 100 if event['group'] >= 3 else 1
    if event['kind'] == 'entry':
        cash -= (0 if perps and event['group'] < 3 else event['price'] * event['qty'] * mult) + event['fee']
        entry_fees[(event['symbol'], event['agent'])] = event['fee']
    elif event['kind'] == 'exit':
        if perps and event['group'] < 3:
            cash += event['net'] + entry_fees[(event['symbol'], event['agent'])]
        else:
            cash += event['price'] * event['qty'] * mult - event['fee']
        entry_fees.pop((event['symbol'], event['agent']), None)
assert math.isclose(cash, after['cash'], abs_tol=1e-7), (cash, after['cash'])
for position in before['positions']:
    if not position['qty']:
        continue
    retained = any(p['symbol'] == position['symbol'] and p['qty'] == position['qty']
                   and p['entry'] == position['entry'] for p in after['positions'])
    closed = any(v['kind'] == 'exit' and v['symbol'] == position['symbol']
                 and v['qty'] == position['qty'] for v in new_events)
    assert retained or closed, f"Unaccounted position: {position['symbol']}"
for group in range(5):
    for agent in range(2):
        b = before['groups'][group]['performance'][agent]
        a = after['groups'][group]['performance'][agent]
        events = [v for v in new_events if v['group'] == group and v['agent'] == agent]
        assert a['entries'] == b['entries'] + sum(v['kind'] == 'entry' for v in events)
        assert a['closed'] == b['closed'] + sum(v['kind'] == 'exit' for v in events)
        assert math.isclose(a['net'], b['net'] + sum(v['net'] for v in events if v['kind'] == 'exit'), abs_tol=1e-7)
print(json.dumps({'cash_reconciled': True, 'positions_retained_or_closed_with_recorded_fills': True,
                  'agent_counters_reconciled': True, 'new_events': len(new_events)}))
