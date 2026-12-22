"""Read-only audit of a frozen NOVA state and its append-only execution ledger.

Usage: python3 nova/tools/analyze_performance.py state.json events.jsonl output.json
No credentials, database writes, broker calls, or policy changes.
"""
import collections
import datetime as dt
import json
import math
import statistics
import sys


def summary(rows):
    n = len(rows)
    wins = [r for r in rows if r['net'] > 0]
    losses = [r for r in rows if r['net'] < 0]
    win_sum = sum(r['net'] for r in wins)
    loss_sum = -sum(r['net'] for r in losses)
    mean_win = win_sum / len(wins) if wins else 0
    mean_loss = loss_sum / len(losses) if losses else 0
    notional = sum(r['notional'] for r in rows)
    return {
        'closed': n, 'wins': len(wins), 'win_rate_pct': 100 * len(wins) / n if n else None,
        'net': sum(r['net'] for r in rows), 'gross_after_spread_and_slippage': sum(r['gross'] for r in rows),
        'fees': sum(r['fees'] for r in rows), 'funding': sum(r['funding'] for r in rows),
        'modeled_slippage_cost': sum(r['slippage_cost'] for r in rows),
        'profit_factor': win_sum / loss_sum if loss_sum else None,
        'mean_win': mean_win, 'mean_loss': mean_loss,
        'break_even_win_rate_at_observed_payoffs_pct': 100 * mean_loss / (mean_win + mean_loss) if mean_win + mean_loss else None,
        'mean_trade_net': sum(r['net'] for r in rows) / n if n else None,
        'notional_weighted_net_bps': 10000 * sum(r['net'] for r in rows) / notional if notional else None,
        'mean_net_bps': statistics.mean(r['net_bps'] for r in rows) if n else None,
        'gross_winners': sum(r['gross'] > 0 for r in rows),
        'positive_gross_turned_net_loss': sum(r['gross'] > 0 and r['net'] <= 0 for r in rows),
        'median_hold_seconds': statistics.median(r['hold_seconds'] for r in rows) if n else None,
        'max_hold_seconds': max((r['hold_seconds'] for r in rows), default=None),
        'median_fill_delay_ms': statistics.median(r['entry_latency_ms'] for r in rows) if n else None,
        'ai_policy_changed_during_position': sum(r['policy_updates_during_hold'] > 0 for r in rows),
        'exit_reasons': dict(collections.Counter(r['reason'] for r in rows)),
    }


def analyze(state, events):
    assert state['ledger'] == 'nova_perp_v2', 'This audit is for the Kraken/Alpaca ledger only'
    watermark = int(max(v['seq'] for v in state['events']))
    events = sorted((v for v in events if v['seq'] <= watermark), key=lambda v: v['seq'])
    assert [int(v['seq']) for v in events] == list(range(1, watermark + 1)), 'Incomplete event export'
    open_positions, policies, updates, trades = {}, {}, collections.Counter(), []
    policy_history = collections.defaultdict(list)
    for v in events:
        g, a = int(v['group']), int(v['agent'])
        key = (g, a)
        if v['kind'] == 'ai_policy':
            policies[g] = v['signal']
            updates[g] += 1
            policy_history[g].append({'at_ms': v['at_ms'], 'threshold': v['signal']})
        elif v['kind'] == 'entry':
            assert key not in open_positions, 'Duplicate open position'
            open_positions[key] = (v, updates[g], policies.get(g) if a else .22 if g == 3 else .25)
        elif v['kind'] == 'exit':
            entry, version, threshold = open_positions.pop(key)
            assert entry['symbol'] == v['symbol'] and entry['side'] == v['side']
            assert math.isclose(entry['qty'], v['qty'], abs_tol=1e-12)
            mult = 100 if g >= 3 else 1
            gross = (v['price'] - entry['price']) * entry['side'] * entry['qty'] * mult
            fees = entry['fee'] + v['fee']
            assert math.isclose(gross - fees - v['funding'], v['net'], abs_tol=1e-8), 'PnL mismatch'
            slip = state['slippage_bps'] / 10000
            quoted_gross = (v['price'] / (1 - v['side'] * slip)
                            - entry['price'] / (1 + entry['side'] * slip)) * v['side'] * v['qty'] * mult
            notional = entry['price'] * entry['qty'] * mult
            trades.append({
                'group': g, 'agent': a, 'symbol': v['symbol'], 'side': v['side'],
                'entry_ms': entry['at_ms'], 'exit_ms': v['at_ms'], 'entry_seq': entry['seq'],
                'exit_seq': v['seq'], 'hold_seconds': (v['at_ms'] - entry['at_ms']) / 1000,
                'net': v['net'], 'gross': gross, 'fees': fees, 'funding': v['funding'],
                'slippage_cost': quoted_gross - gross, 'notional': notional,
                'net_bps': v['net'] / notional * 10000, 'entry_signal': entry['signal'],
                'entry_latency_ms': entry['latency_ms'], 'exit_latency_ms': v['latency_ms'],
                'reason': v['reason'], 'threshold_at_entry': threshold,
                'policy_updates_during_hold': updates[g] - version if a else 0,
            })
    for g in range(5):
        for a in range(2):
            rows = [r for r in trades if r['group'] == g and r['agent'] == a]
            stats = state['groups'][g]['performance'][a]
            assert len(rows) == stats['closed'] and sum(r['net'] > 0 for r in rows) == stats['wins']
            assert math.isclose(sum(r['net'] for r in rows), stats['net'], abs_tol=1e-8)
            assert math.isclose(sum(r['gross'] for r in rows), stats['gross'], abs_tol=1e-8)
            open_fee = open_positions.get((g, a), ({'fee': 0},))[0]['fee']
            assert math.isclose(sum(r['fees'] for r in rows) + open_fee, stats['fees'], abs_tol=1e-8)
    switches = []
    for g in range(3):
        rows = sorted((r for r in trades if r['group'] == g), key=lambda r: r['entry_ms'])
        for previous, following in zip(rows, rows[1:]):
            switches.append({'group': g, 'gap_seconds': (following['entry_ms'] - previous['exit_ms']) / 1000,
                             'opposite_side': following['side'] != previous['side']})
    last = state['now_ms']
    first = min(v['at_ms'] for v in events)
    by_threshold = {}
    for low, high in [(0, .35), (.35, .5), (.5, .65), (.65, 1)]:
        rows = [r for r in trades if r['agent'] == 1 and r['threshold_at_entry'] is not None
                and low <= r['threshold_at_entry'] < high]
        by_threshold[f'{low:.2f} <= threshold < {high:.2f}'] = summary(rows)
    return {
        'as_of_utc': dt.datetime.fromtimestamp(last / 1000, dt.timezone.utc).isoformat(),
        'first_event_utc': dt.datetime.fromtimestamp(first / 1000, dt.timezone.utc).isoformat(),
        'sample_hours': (last - first) / 3600000, 'watermark': watermark, 'events_checked': len(events),
        'reconciled_to_snapshot': True, 'portfolio_marked_net': state['equity'] - state['capital'],
        'all': summary(trades), 'deterministic': summary([r for r in trades if not r['agent']]),
        'ai': summary([r for r in trades if r['agent']]),
        'by_asset_agent': [{ 'asset': state['groups'][g]['asset'], 'agent': a,
                            **summary([r for r in trades if r['group'] == g and r['agent'] == a])}
                           for g in range(5) for a in range(2)],
        'by_exit_reason': {reason: summary([r for r in trades if r['reason'] == reason])
                           for reason in sorted({r['reason'] for r in trades})},
        'by_side': {side: summary([r for r in trades if r['side'] == direction])
                    for side, direction in [('long', 1), ('short', -1)]},
        'ai_threshold_cohorts_descriptive_not_causal': by_threshold,
        'entry_signal_abs_median': statistics.median(abs(r['entry_signal']) for r in trades),
        'median_gap_between_closed_and_next_entry_seconds': statistics.median(r['gap_seconds'] for r in switches) if switches else None,
        'side_switches': sum(r['opposite_side'] for r in switches), 'consecutive_trade_pairs': len(switches),
        'side_switches_within_90_seconds': sum(r['opposite_side'] and r['gap_seconds'] <= 90 for r in switches),
        'policy_threshold_history': dict(policy_history), 'trades': trades,
        'limitations': ['Local paper execution; indicative options are not executable OPRA prices.',
                       'One short market window; trades are dependent and agent allocation is not randomized.',
                       'Gross already includes spread and modeled slippage; fee-only losses are not the entire issue.',
                       'No stored quote trajectories, entry feature vectors, or policy weight/revision attribution.',
                       'Cannot reconstruct MFE/MAE or valid counterfactual exits from fill events alone.'],
    }


if __name__ == '__main__':
    with open(sys.argv[1]) as source:
        state = json.load(source)
    with open(sys.argv[2]) as source:
        events = [json.loads(line) for line in source if line.strip()]
    result = analyze(state, events)
    with open(sys.argv[3], 'w') as output:
        json.dump(result, output, indent=2, allow_nan=False)
        output.write('\n')
    print(json.dumps({k: result[k] for k in ('as_of_utc', 'sample_hours', 'watermark', 'all', 'deterministic', 'ai', 'by_exit_reason',
                                           'median_gap_between_closed_and_next_entry_seconds', 'side_switches', 'consecutive_trade_pairs',
                                           'side_switches_within_90_seconds')}, indent=2))
