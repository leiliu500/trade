"""Compare a predeclared cost-filter hypothesis with the same C engine and recorded quotes.

No optimization, market downloads, AI requests, live database access or policy writes.
Docker replay containers run with no network and no credentials. Results are diagnostic.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import tempfile


def compare(data,image):
    root=Path(__file__).resolve().parents[1]
    config=json.loads((root/'config/paper.json').read_text())
    runtime=data['runtime'];policy=runtime['effective_policy']
    for key in config:
        if key in runtime and isinstance(runtime[key],(bool,int,float,str)):config[key]=runtime[key]
    config.update(policy['config']);config['ai']=False;config['deterministic']=True
    quotes=data['quotes'];instrument=data['instrument']
    if len(quotes)<200:raise ValueError('At least two hundred quote observations are required')
    if any(b['time_ms']<=a['time_ms'] for a,b in zip(quotes,quotes[1:])):
        raise ValueError('Quotes are not strictly ordered')
    gap=max(b['time_ms']-a['time_ms'] for a,b in zip(quotes,quotes[1:]))
    if gap>90000:raise ValueError('Quote coverage has a gap exceeding ninety seconds')
    inferred=sum('suspended' not in q['payload'] or 'post_only' not in q['payload'] for q in quotes)
    results=[]
    # The hypothesis is fixed before seeing either half; neither half is used to fit parameters.
    for name,rows in [('full',quotes),('first_half',quotes[:len(quotes)//2]),('second_half',quotes[len(quotes)//2:])]:
        lanes={}
        for lane,enabled in [('baseline',False),('cost_filtered',True)]:
            with tempfile.TemporaryDirectory(prefix='perplab-det-replay-') as directory:
                work=Path(directory);cfg=dict(config,deterministic_cost_gate=enabled,knowledge='/replay/knowledge.json')
                (work/'config.json').write_text(json.dumps(cfg))
                (work/'knowledge.json').write_text(json.dumps(policy['knowledge']))
                with (work/'ticks.csv').open('w') as stream:
                    stream.write(f"# perplab,{data['source']['symbol']},{instrument['qty_step']},{instrument['tick_size']}\n")
                    for row in rows:
                        p=row['payload']
                        if p.get('suspended') or p.get('post_only') or p.get('engine_reason')=='market_not_executable':
                            raise ValueError('CSV replay cannot represent a suspended/post-only market; use a complete executable interval')
                        stream.write(','.join(str(v) for v in [row['time_ms']]+[p[key] for key in ('bid','ask','bid_size','ask_size','mark','funding_hourly')])+'\n')
                result=subprocess.run(['docker','run','--rm','--network','none','--read-only','--cap-drop','ALL',
                    '--security-opt','no-new-privileges:true','--user',str(os.getuid()),
                    '-v',str(work)+':/replay',image,'replay','--config','/replay/config.json','--input','/replay/ticks.csv',
                    '--steps','0','--db','/replay/results.db','--ai','off','--quiet'],capture_output=True,text=True,check=True)
                summary=json.loads(result.stdout.strip().splitlines()[-1])
                with sqlite3.connect(work/'results.db') as conn:
                    reasons=dict(conn.execute('SELECT reason,count(*) FROM decisions GROUP BY reason'))
                    equities=[r[0] for r in conn.execute('SELECT equity FROM decisions ORDER BY id')]
                    peak=config['initial_balance'];drawdown=0
                    for equity in equities:peak=max(peak,equity);drawdown=max(drawdown,peak-equity)
                    wins=conn.execute("SELECT count(*) FROM fills WHERE kind='close' AND net>0").fetchone()[0]
                lanes[lane]=dict(summary,wins=wins,max_drawdown_usd=drawdown,decisions=reasons,
                                equity_change=summary['equity']-config['initial_balance'])
        results.append(dict(window=name,start_ms=rows[0]['time_ms'],end_ms=rows[-1]['time_ms'],quotes=len(rows),lanes=lanes))
    return dict(policy_version=runtime['policy_version'],run_id=data['run_id'],instrument=instrument,
                maximum_quote_gap_ms=gap,status_inferred_quotes=inferred,results=results,
                hypothesis='Only deterministic_cost_gate changes: require directional observed movement >= same-quote round-trip cost + 2 bps, price beyond the fast average in the entry direction, and directional book pressure >= -0.35. No parameter search.',
                profitable_improvement_established=False,
                interpretation='Short historical diagnostics, not an out-of-sample profitability test. Each lane/window starts flat with empty memory; AI is disabled. End positions remain open and are marked to market, never silently discarded or force-closed. Zero trades can avoid costs but cannot establish profitable alpha. Forward validation is required.')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('export',type=Path);parser.add_argument('--image',default='perplab-system:1')
    args=parser.parse_args();raw=args.export.read_bytes();result=compare(json.loads(raw),args.image)
    result['input_sha256']=hashlib.sha256(raw).hexdigest()
    print(json.dumps(result,indent=2,allow_nan=False))


if __name__=='__main__':main()
