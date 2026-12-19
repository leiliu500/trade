import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile

binary=sys.argv[1] if len(sys.argv)>1 else './build/opportunity_scan'
with tempfile.TemporaryDirectory() as directory:
    full=Path(directory)/'full.ndjson'
    prefix=Path(directory)/'prefix.ndjson'
    rows=[]
    for n in range(240):
        t=1700000000000+n*1000
        markets=[]
        for symbol,base in [('BTC/USD',100),('ETH/USD',20)]:
            p=base*math.exp(n*.0001)
            markets.append({'symbol':symbol,'bid':p-.0001,'ask':p+.0001,'fresh':True,'quote_ts':t})
        rows.append({'session_id':1,'timestamp':t,'config':{'fee_bps':80,'slippage_bps':2},'markets':markets})
    full.write_text(''.join(json.dumps(r)+'\n' for r in rows))
    prefix.write_text(''.join(json.dumps(r)+'\n' for r in rows[:151]))
    def scan(path):
        result=subprocess.run([binary,str(path)],capture_output=True,text=True,check=True)
        return [json.loads(line) for line in result.stdout.splitlines()]
    signals=scan(full)
    assert len(signals)>0
    assert {s['symbol'] for s in signals}=={'BTC/USD','ETH/USD'}
    assert [s for s in signals if s['timestamp']<=rows[150]['timestamp']]==scan(prefix)
    assert all(s['range_coverage']<1 for s in signals)
    prefix.write_text(json.dumps(rows[2])+'\n'+json.dumps(rows[1])+'\n')
    assert subprocess.run([binary,str(prefix)],capture_output=True).returncode!=0
print('PASS: C research scanner detects both markets, preserves prefix causality, keeps cost veto visible and rejects out-of-order input')
