#!/usr/bin/env python3
"""Audit a frozen database export and C-scanned candidates. No parameter optimization or fictitious trade fills."""
import argparse
import bisect
from collections import Counter, deque
from datetime import datetime, timezone
import json
import math
from pathlib import Path
import statistics

def iso(ms):
    return datetime.fromtimestamp(ms / 1000, timezone.utc).isoformat()

def net_bps(entry, exit_price):
    fee, slip = entry['fee_bps']/10000, entry['slippage_bps']/10000
    return 10000*(exit_price*(1-slip)*(1-fee)/(entry['ask']*(1+slip)*(1+fee))-1)

def oracle_bound(points, horizon):
    """Optimistic quote-only bound, ignoring stops, depth, and intraperiod gaps."""
    window, j, best, gross_best, positives, assessed = deque(), 0, None, None, 0, 0
    for entry in points:
        while j < len(points) and points[j]['timestamp'] <= entry['timestamp']+horizon*1000:
            while window and points[window[-1]]['bid'] <= points[j]['bid']:
                window.pop()
            window.append(j)
            j += 1
        while window and points[window[0]]['timestamp'] < entry['timestamp']+1000:
            window.popleft()
        if not window:
            continue
        exit_point = points[window[0]]
        net = net_bps(entry, exit_point['bid'])
        gross = 10000*(exit_point['bid']/entry['ask']-1)
        assessed += 1
        positives += net > 0
        if best is None or net > best['net_bps']:
            best = {'entry_timestamp':entry['timestamp'], 'exit_timestamp':exit_point['timestamp'],
                    'entry_ask':entry['ask'], 'exit_bid':exit_point['bid'], 'gross_bps':gross, 'net_bps':net,
                    'elapsed_seconds':(exit_point['timestamp']-entry['timestamp'])/1000}
        gross_best = gross if gross_best is None else max(gross_best,gross)
    return {'assessed_starts':assessed,'positive_starts':positives,'max_gross_bps':gross_best,'best':best}

def summary(values):
    if not values:
        return {'n':0,'mean_net_bps':None,'median_net_bps':None,'win_rate_pct':None,'best_net_bps':None}
    return {'n':len(values),'mean_net_bps':statistics.mean(values),'median_net_bps':statistics.median(values),
            'win_rate_pct':100*sum(v>0 for v in values)/len(values),'best_net_bps':max(values)}

def distribution(values):
    ordered=sorted(values)
    return {key:ordered[int((len(ordered)-1)*p)] if ordered else None for key,p in [('p50',.5),('p95',.95),('p99',.99)]}

def audit(rows, candidates):
    if not rows:
        raise ValueError('empty sample export')
    if any(rows[i]['timestamp'] < rows[i-1]['timestamp'] for i in range(1,len(rows))):
        raise ValueError('samples must be chronological')
    split = rows[0]['timestamp'] + int(.70*(rows[-1]['timestamp']-rows[0]['timestamp']))
    groups = {s:[] for s in ['BTC/USD','ETH/USD']}
    gates = {s:Counter() for s in groups}
    for row in rows:
        for m in row['markets']:
            if m['symbol'] not in groups:
                continue
            gates[m['symbol']][m['gate']] += 1
            if not m['fresh'] or not 0 < m['bid'] <= m['ask'] or not 0 <= row['timestamp']-m['quote_ts'] <= 5000:
                continue
            groups[m['symbol']].append({**m,'timestamp':row['timestamp'],'session_id':row['session_id'],
                                       'fee_bps':row['config']['fee_bps'],'slippage_bps':row['config']['slippage_bps']})
    report={'started_at':iso(rows[0]['timestamp']),'ended_at':iso(rows[-1]['timestamp']),
            'snapshot_samples':len(rows),'chronological_split':iso(split),'symbols':{},
            'limitations':['One-second stored quotes cannot reconstruct original subsecond execution or full order flow.',
                           'Hindsight bounds use recorded fresh bid/ask endpoints; they ignore stops, market depth and intraperiod gaps and are not achievable strategy results.',
                           'Candidate outcomes use delayed quote entries and fixed-horizon quote exits, not portfolio fills; outcomes may overlap and are correlated.',
                           'Rules were fixed before candidate outcome evaluation, after viewing aggregate ranges. Later-period comparisons are diagnostic, not a pristine blind validation set.',
                           'No fees, holding limits or production entry gates were lowered to manufacture trades.']}
    for symbol, points in groups.items():
        times=[p['timestamp'] for p in points]
        signals=[c for c in candidates if c['symbol']==symbol]
        detail={'fresh_samples':len(points),'gate_counts':dict(gates[symbol]),'fee_bps_per_side':sorted({p['fee_bps'] for p in points}),
                'hindsight_bounds':{str(h):oracle_bound(points,h) for h in [30,120,300,1800,3600]},
                'candidates':len(signals),'candidates_with_range_below_cost':sum(c['range_coverage']<1 for c in signals),'candidate_outcomes':{}}
        trade_ages=[p['trade_age_ms'] for p in points if p.get('trade_age_ms') is not None]
        detail['market_metrics']={'spread_bps':distribution([p.get('spread_bps',10000*(p['ask']-p['bid'])/p['bid']) for p in points]),
             'quote_age_ms':distribution([p['timestamp']-p['quote_ts'] for p in points]),'trade_age_ms':distribution(trade_ages),
             'trade_age_over_3s_fraction':sum(t>3000 for t in trade_ages)/len(trade_ages) if trade_ages else None,
             'absolute_midpoint_moves_bps':{}}
        for horizon in [1,5,30,120]:
            changes=[]
            for p in points:
                j=bisect.bisect_left(times,p['timestamp']+horizon*1000)
                if j<len(points) and times[j]-p['timestamp']-horizon*1000<=1500 and points[j]['session_id']==p['session_id']:
                    changes.append(abs(10000*math.log((points[j]['ask']+points[j]['bid'])/(p['ask']+p['bid']))))
            detail['market_metrics']['absolute_midpoint_moves_bps'][str(horizon)]={**distribution(changes),'n':len(changes)}
        for name in ['breakout continuation','pullback recovery']:
            selected=[c for c in signals if c['candidate']==name]
            studies={}
            for horizon in [30,120]:
                results={'earlier':[],'later':[]};gross_results={'earlier':[],'later':[]};censored=0
                for c in selected:
                    start=bisect.bisect_left(times,c['timestamp']+1000)
                    while start<len(points) and points[start]['quote_ts']<=c['timestamp']:
                        start+=1
                    if start>=len(points) or times[start]-c['timestamp']>5000 or points[start]['session_id']!=c['session_id']:
                        censored+=1;continue
                    entry=points[start]
                    target=entry['timestamp']+horizon*1000
                    end=bisect.bisect_left(times,target)
                    if end>=len(points) or times[end]-target>5000 or points[end]['session_id']!=c['session_id']:
                        censored+=1;continue
                    # Remove outcomes crossing the chronological split; do not let earlier labels use later data.
                    if c['timestamp']<split<=times[end]:
                        censored+=1;continue
                    period='earlier' if c['timestamp']<split else 'later'
                    results[period].append(net_bps(entry,points[end]['bid']))
                    gross_results[period].append(10000*(points[end]['bid']/entry['ask']-1))
                studies[str(horizon)]={'censored':censored}
                for period in ['earlier','later']:
                    gross=gross_results[period]
                    studies[str(horizon)][period]={**summary(results[period]),
                        'mean_gross_bid_ask_move_bps':statistics.mean(gross) if gross else None,
                        'positive_gross_move_count':sum(v>0 for v in gross)}
            detail['candidate_outcomes'][name]={'detected':len(selected),'fixed_horizon_seconds':studies}
        report['symbols'][symbol]=detail
    return report

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('samples');parser.add_argument('candidates');parser.add_argument('--output',required=True)
    args=parser.parse_args()
    rows=[json.loads(line) for line in Path(args.samples).read_text().splitlines() if line.strip()]
    candidates=[json.loads(line) for line in Path(args.candidates).read_text().splitlines() if line.strip()]
    report=audit(rows,candidates)
    Path(args.output).write_text(json.dumps(report,indent=2,allow_nan=False)+'\n')
    print(json.dumps(report,indent=2,allow_nan=False))
