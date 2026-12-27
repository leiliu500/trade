"""Reconcile the Kraken paper ledger and compare fixed sampled-quote rules offline."""
import argparse
import collections
from datetime import datetime, timezone
import json
import math
from pathlib import Path
import statistics
import subprocess

from analyze_performance import analyze, summary


def iso(at):
    return datetime.fromtimestamp(at / 1000, timezone.utc).isoformat()


def describe(trades):
    result = summary(trades)
    # These fields describe the original policy schedule, not independent treatments.
    result.pop('ai_policy_changed_during_position')
    result['never_positive_at_observed_marks'] = sum(t['peak'] <= 0 for t in trades)
    result['positive_mark_then_loss'] = sum(t['peak'] > 0 and t['net'] < 0 for t in trades)
    result['net_without_fees_funding_or_slippage_same_book_fills'] = (
        result['gross_after_spread_and_slippage'] + result['modeled_slippage_cost'])
    return result


def grouped(rows, key):
    groups = collections.defaultdict(list)
    for r in rows:
        groups[key(r)].append(r)
    return {name: describe(group) for name, group in groups.items()}


def actuals(snapshot, events):
    audit = analyze(snapshot, events)
    event = {int(v['seq']): v for v in events}
    lifetime = [t for t in audit['trades'] if t['group'] < 3]
    trades = []
    previous = {}
    for t in lifetime:
        opening = event[t['entry_seq']]
        decision = opening.get('decision', {})
        if decision.get('strategy_version') != 3:
            continue
        closing = event[t['exit_seq']]['decision']
        assert closing['entry_seq'] == opening['seq'] == decision['entry_seq']
        assert closing['strategy_version'] == 3
        t['peak'] = closing['mfe_net_bps']
        t['threshold_at_entry'] = decision['threshold']
        assert t['peak'] + 1e-7 >= max(t['net_bps'], 0)
        last = previous.get(t['symbol'])
        if last:
            t['gap'] = (t['entry_ms'] - last['exit_ms']) / 1000
            t['flip'] = last['side'] != t['side']
            assert t['gap'] >= 0
        previous[t['symbol']] = t
        trades.append(t)
    for g, market in enumerate(snapshot['groups'][:3]):
        for j, agent in enumerate(market['performance']):
            stats = agent['current_strategy']
            rows = [t for t in trades if (t['group'], t['agent']) == (g, j)]
            assert len(rows) == stats['closed'] and sum(t['net'] > 0 for t in rows) == stats['wins']
            for field in ('net', 'gross', 'fees', 'funding'):
                assert math.isclose(sum(t[field] for t in rows), stats[field], abs_tol=1e-7)
    pairs = [t for t in trades if 'gap' in t]
    quick = [t for t in pairs if t['gap'] <= 90]
    agents = ['deterministic', 'AI']
    return {
        'watermark': audit['watermark'], 'v3_since_utc': iso(snapshot['strategy_since_ms']),
        'as_of_utc': iso(snapshot['now_ms']), 'reconciled': True,
        'lifetime_crypto': summary(lifetime), 'v3': describe(trades),
        'v3_by_symbol': grouped(trades, lambda t: t['symbol']),
        'v3_by_agent': grouped(trades, lambda t: agents[t['agent']]),
        'v3_by_symbol_agent': grouped(trades, lambda t: t['symbol']+' '+agents[t['agent']]),
        'v3_by_side': grouped(trades, lambda t: 'long' if t['side'] > 0 else 'short'),
        'v3_by_reason': grouped(trades, lambda t: t['reason']),
        'v3_by_intent_score': grouped(trades, lambda t: 'below 0.50' if abs(t['entry_signal']) < .5 else '0.50 or higher'),
        'same_symbol_pairs': len(pairs),
        'median_reentry_s': statistics.median(t['gap'] for t in pairs) if pairs else None,
        'within_90s': describe(quick), 'opposite_within_90s': describe([t for t in quick if t['flip']]),
        'open_crypto': [{'symbol': p['symbol'], 'marked_net': p['unrealized']} for p in snapshot['positions']
                        if p['group'] < 3 and p['qty'] > 0],
        'ai_policies_expired_at_snapshot': [g['asset'] for g in snapshot['groups'][:3]
                                            if g['ai_policy']['expires_ms'] <= snapshot['now_ms']],
    }


def replay(quotes, start, end, slippage):
    binary = Path(__file__).resolve().parents[2] / 'build' / 'audit-nova-crypto'
    output = subprocess.check_output([binary, quotes, str(int(start)), str(int(end)), str(slippage)], text=True)
    info, *cases = map(json.loads, output.splitlines())
    if slippage != 2:  # The recorded cost-scaled features use 2 bps.
        info.pop('matching_features')
    for case in cases:
        assert case['wins'] <= case['closed']
        for asset in case['assets']:
            assert asset['entries'] == asset['closed'] + int(asset['open'])
            if case['case'] == 'adaptive':
                assert sum(asset['setups'].values()) == asset['entries']
        assert math.isclose(sum(a['net'] for a in case['assets']), case['closed_net'], abs_tol=1e-7)
        if not any(a['open'] for a in case['assets']):
            assert math.isclose(case['closed_net'], case['marked_net'], abs_tol=1e-7)
    return {**info, 'start_utc': iso(start), 'end_exclusive_utc': iso(end),
            'slippage_bps_per_side': slippage, 'cases': {c.pop('case'): c for c in cases}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('state', 'events', 'quotes', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--split', required=True, help='ISO 8601 with UTC offset, e.g. 2026-12-22T20:00:00+00:00')
    args = parser.parse_args()
    split = datetime.fromisoformat(args.split)
    if split.tzinfo is None:
        parser.error('Supply a timezone on the sample split')
    cut = int(split.timestamp()*1000)
    snapshot = json.loads(args.state.read_text())
    with args.events.open() as src:
        events = [json.loads(line) for line in src if line.strip()]
    if (snapshot['strategy_version'], snapshot['crypto_size'], snapshot['crypto_fee_bps'],
            snapshot['slippage_bps'], snapshot['funding_bps_hour'], snapshot['capital']) != (3, 100, 5, 2, 1, 10000):
        parser.error('Unexpected strategy or cost settings. Check replay defaults before comparing.')
    start, end = int(snapshot['strategy_since_ms']), int(snapshot['now_ms'])+1
    if not start < cut < end:
        parser.error('Split must be within the strategy period')
    results = {'actual': actuals(snapshot, events), 'replay': {}, 'limits': [
        'Only the actual ledger section reports executed paper trades. Results are not broker fills.',
        'Replay starts flat at each boundary, deterministic only, crypto only. It uses sampled books and recorded flow.',
        'Every case uses the daily 10% paper limit, without the historical options halt or operator actions.',
        'The stress test increases slippage from 2 to 3 bps per side, including in cost-based signals and exits.',
        'The development window informed the rule choices. One later window cannot establish repeatability.'
    ]}
    for label, lo, hi in [('development', start, cut), ('later', cut, end)]:
        for cost in (2, 3):
            trial = replay(args.quotes, lo, hi, cost)
            results['replay'][label + ('_stress' if cost == 3 else '')] = trial
            print(label, cost, trial['samples'], 'samples')
            for name in ('v3', 'combined', 'selective', 'resumption', 'adaptive'):
                t = trial['cases'][name]
                print(f"  {name:<12} {t['wins']}/{t['closed']} won, closed {t['closed_net']:.2f}, marked {t['marked_net']:.2f}")
    args.output.write_text(json.dumps(results, indent=2, allow_nan=False)+'\n')


if __name__ == '__main__':
    main()
