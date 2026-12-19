import importlib.util
from pathlib import Path
import random
import unittest

spec=importlib.util.spec_from_file_location('audit',Path(__file__).resolve().parent.parent/'scripts/audit_database.py')
audit=importlib.util.module_from_spec(spec)
spec.loader.exec_module(audit)

class AuditTests(unittest.TestCase):
    def test_hindsight_bound_matches_brute_force(self):
        rng=random.Random(112)
        points=[{'timestamp':100000+n*1000,'bid':100+rng.random()*5,'ask':106+rng.random(),
                 'fee_bps':80,'slippage_bps':2} for n in range(40)]
        result=audit.oracle_bound(points,7)
        values=[]
        for p in points:
            exits=[x['bid'] for x in points if p['timestamp']+1000<=x['timestamp']<=p['timestamp']+7000]
            if exits:values.append(audit.net_bps(p,max(exits)))
        self.assertEqual(result['assessed_starts'],len(values))
        self.assertAlmostEqual(result['best']['net_bps'],max(values))
        self.assertEqual(result['positive_starts'],sum(v>0 for v in values))

    def test_fee_accounting(self):
        p={'ask':100,'fee_bps':80,'slippage_bps':2}
        self.assertLess(audit.net_bps(p,101.5),0)
        self.assertGreater(audit.net_bps(p,102),0)
        self.assertAlmostEqual(audit.net_bps({'ask':100,'fee_bps':0,'slippage_bps':0},101),100)

    def test_split_purges_future_labels(self):
        rows=[]
        for i in range(201):
            t=100000+i*1000
            market={'symbol':'BTC/USD','bid':100,'ask':100.01,'quote_ts':t,'fresh':True,'gate':'edge below costs'}
            rows.append({'timestamp':t,'session_id':1,'markets':[market],'config':{'fee_bps':80,'slippage_bps':2}})
        candidates=[{'timestamp':230000,'session_id':1,'symbol':'BTC/USD','candidate':'breakout continuation','range_coverage':.1}]
        result=audit.audit(rows,candidates)['symbols']['BTC/USD']['candidate_outcomes']['breakout continuation']['fixed_horizon_seconds']['30']
        self.assertEqual(result['earlier']['n'],0)
        self.assertEqual(result['later']['n'],0)
        self.assertEqual(result['censored'],1)

if __name__=='__main__':unittest.main()
