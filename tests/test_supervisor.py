import copy
import unittest
from unittest.mock import patch

from supervisor.metrics import accounting_audit, evaluate_trial, paired_trades, summarize, loss_diagnostics
from supervisor.policy import validate, validate_review
from supervisor.reviewer import request_review
from supervisor.latency import record
from supervisor.experiments import verdict, proposal, RISK_KEYS


def baseline_policy():
    return dict(config=dict(deterministic=True, ai=True, pulse=True, recoil=True, explore=True,
                            ai_priority=False, tool_market_features=True, tool_skill_memory=True, tool_costs=True, ai_event_driven=False, deterministic_cost_gate=False,
                            explore_ms=15000, cooldown_ms=5000, max_hold_ms=60000, min_move_bps=0,
                            ai_confidence_min=.55, memory_weight=1, ai_profile='balanced'),
                knowledge=dict(pulse_threshold=.25, recoil_threshold=.65, fast_ms=2000, slow_ms=15000,
                               vol_ms=10000, pulse_momentum_weight=.65, pulse_pressure_weight=.35, explore_size=.25), lesson='')


class LatencyTests(unittest.TestCase):
    def test_rolling_window_and_failure_count(self):
        stats={}
        for value in range(1,201):record(stats,value,failed=value==200)
        self.assertEqual(stats['count'],200)
        self.assertEqual(stats['window_count'],128)
        self.assertEqual(stats['last_ms'],200)
        self.assertEqual(stats['mean_ms'],136.5)
        self.assertEqual(stats['p50_ms'],136)
        self.assertEqual(stats['p95_ms'],194)
        self.assertEqual(stats['failures'],1)
        self.assertTrue(stats['last_failed'])
        self.assertGreater(stats['observed_ms'],0)
        with self.assertRaises(ValueError):record(stats,float('nan'))
        with self.assertRaises(ValueError):record(stats,-1)


class PolicyTests(unittest.TestCase):
    def test_legacy_cost_gate_defaults_off_and_counts_as_a_change(self):
        legacy=baseline_policy();del legacy['config']['deterministic_cost_gate']
        self.assertFalse(validate(legacy)['config']['deterministic_cost_gate'])
        candidate=validate(legacy);candidate['config']['deterministic_cost_gate']=True
        validate_review(dict(action='trial',summary='cost coverage',policy=candidate),legacy)
    def test_schedule_changes_require_experimental_evidence(self):
        current=baseline_policy();candidate=copy.deepcopy(current);candidate['config']['ai_event_driven']=True
        review=dict(action='trial',summary='faster',policy=candidate)
        with self.assertRaises(ValueError):validate_review(review,current)
        validate_review(review,current,allow_schedule_change=True)
        legacy=baseline_policy();del legacy['config']['ai_event_driven']
        self.assertFalse(validate(legacy)['config']['ai_event_driven'])
    def test_valid_and_copied(self):
        p=baseline_policy()
        result=validate(p)
        self.assertEqual(p,result)
        result['config']['ai']=False
        self.assertTrue(p['config']['ai'])

    def test_reject_protected_fields_and_invalid_types(self):
        for key,value in [('leverage',100),('stop_bps',1000),('order_usd',100000),('ai_url','http://example.com'),
                          ('min_move_bps',float('nan')),('max_hold_ms',True),('max_hold_ms',600001),
                          ('tool_costs',False),('ai_confidence_min',.2),('ai_profile','execute arbitrary code')]:
            p=baseline_policy();p['config'][key]=value
            with self.subTest(key=key,value=value),self.assertRaises(ValueError): validate(p)
        p=baseline_policy();p['config']['ai']=p['config']['deterministic']=False
        with self.assertRaises(ValueError):validate(p)
        p=baseline_policy();p['knowledge']['pulse_pressure_weight']=.8
        with self.assertRaises(ValueError):validate(p)
        p=baseline_policy();p['knowledge']['slow_ms']=2000
        with self.assertRaises(ValueError):validate(p)
        p=baseline_policy();p['lesson']='é'*500
        with self.assertRaises(ValueError):validate(p)

    def test_trial_change_limit(self):
        current=baseline_policy();p=copy.deepcopy(current)
        r=dict(action='trial',summary='test',policy=p)
        with self.assertRaises(ValueError):validate_review(r,current)
        p['config']['explore']=False
        validate_review(r,current)
        for key in ('pulse','recoil','ai_priority','tool_market_features'):p['config'][key]=not p['config'][key]
        with self.assertRaises(ValueError):validate_review(r,current)

    def test_api_refusal_or_truncation_does_not_make_policy(self):
        import json
        for choice in [dict(finish_reason='length',message={'content':'{}'}),dict(finish_reason='stop',message={'refusal':'no'})]:
            with patch.dict('os.environ',{'OPENAI_API_KEY':'test'}),patch('urllib.request.urlopen') as call:
                call.return_value.__enter__.return_value.read.return_value=json.dumps({'choices':[choice]}).encode()
                with self.assertRaises(ValueError):request_review({},baseline_policy(),[])


class ExperimentTests(unittest.TestCase):
    def test_promotion_requires_costs_sample_policy_match_and_positive_evidence(self):
        runtime={key:1 for key in RISK_KEYS};runtime.update(policy_version=7,ai_model='test')
        run=dict(status='completed',parent_policy=7,metadata={**{key:1 for key in RISK_KEYS},'model':'test'})
        baseline=dict(closed=30,audit_ok=True,side=0,cost_complete=True,failures=0,requests=30,all_in_net=-1,all_in_bps=-10,max_drawdown_usd=1,net_bps_lower_buffer=-5,signal_observations={'mean_advice_age_ms':7000})
        event=dict(baseline,all_in_net=1,all_in_bps=10,max_drawdown_usd=.5,net_bps_lower_buffer=5,api_usage={'event_requests':10},signal_observations={'mean_advice_age_ms':3000})
        lanes=dict(baseline=baseline,event=event)
        self.assertTrue(verdict(run,lanes,runtime,True)['eligible'])
        for key,value in [('closed',19),('requests',19),('api_usage',{'event_requests':0}),('signal_observations',{'mean_advice_age_ms':7000}),('audit_ok',False),('side',1),('cost_complete',False),('failures',1),('all_in_net',-.01),('net_bps_lower_buffer',0),('max_drawdown_usd',2)]:
            changed=copy.deepcopy(lanes);changed['event'][key]=value
            with self.subTest(key=key):self.assertFalse(verdict(run,changed,runtime,True)['eligible'])
        self.assertFalse(verdict(run,lanes,dict(runtime,policy_version=8),True)['eligible'])
        self.assertFalse(verdict(run,lanes,runtime,False)['eligible'])
        self.assertFalse(verdict(dict(run,status='interrupted'),lanes,runtime,True)['eligible'])
        p=proposal(dict(id=1,assessment={'eligible':True}),baseline_policy())
        self.assertTrue(p['policy']['config']['ai_event_driven'])
        self.assertEqual(p['policy']['config']['max_hold_ms'],60000)
        self.assertIsNone(proposal(dict(id=1,assessment={'eligible':False}),baseline_policy()))


class MetricsTests(unittest.TestCase):
    def test_cost_decomposition_does_not_double_count_execution_costs(self):
        trades=[dict(agent='deterministic',skill='pulse',net=-.12,gross=-.02,fees=.1,funding=0,notional=100,hold_ms=60000,reason='time_exit'),
                dict(agent='deterministic',skill='recoil',net=-.06,gross=.05,fees=.1,funding=.01,notional=100,hold_ms=60000,reason='time_exit')]
        report=loss_diagnostics(trades);m=report['deterministic']
        self.assertAlmostEqual(m['net'],m['gross']-m['fees']-m['funding'])
        self.assertAlmostEqual(m['fee_bps'],10)
        self.assertEqual(m['gross_positive_net_nonpositive'],1)
        self.assertEqual(m['time_exit_fraction'],1)
        self.assertEqual(report['skills']['explore']['closed'],0)
    def test_roundtrip_fees_funding_and_owner(self):
        opened=dict(id=1,time_ms=1000,kind='open',side=1,entry_agent='ai',skill='ai',policy_version=3,price=100,qty=2,fee=.1,net=0,reason='agent_entry')
        closed=dict(opened,id=2,time_ms=61000,kind='close',side=-1,price=101,fee=.101,net=1.789,reason='time_exit')
        trades,errors=paired_trades([opened,closed])
        self.assertEqual(errors,0)
        result=summarize(trades)
        self.assertEqual(trades[0]['agent'],'ai')
        self.assertEqual(trades[0]['version'],3)
        self.assertAlmostEqual(result['gross'],2)
        self.assertAlmostEqual(result['fees'],.201)
        self.assertAlmostEqual(result['funding'],.01)
        self.assertAlmostEqual(result['net_bps'],89.45)
        self.assertEqual(result['mean_hold_ms'],60000)
        self.assertEqual(result['time_exits'],1)
        closed['policy_version']=4
        self.assertEqual(paired_trades([opened,closed])[1],1)

    def test_account_reconciliation(self):
        totals=dict(entries=21,closed=20,wins=1,net=-1.2,fees=2,pairing_errors=0)
        account=dict(entries=21,exits=20,realized_net=-1.2,fees=2,side=1)
        self.assertTrue(accounting_audit(totals,account)['ok'])
        account['realized_net']=0
        self.assertFalse(accounting_audit(totals,account)['ok'])
        account.update(realized_net=-1.2,balance=9998,funding=0)
        totals['gross']=0
        self.assertTrue(accounting_audit(totals,account,10000)['ok'])
        account['balance']=10000
        self.assertFalse(accounting_audit(totals,account,10000)['ok'])

    def test_empty_sample_never_invents_performance(self):
        metrics=summarize([])
        self.assertIsNone(metrics['net_bps'])
        self.assertEqual(evaluate_trial({'net_bps':-10},metrics,0)[0],'evaluating')
        self.assertEqual(evaluate_trial({'net_bps':-10},metrics,1800000)[0],'rollback')

    def test_retention_requires_sample_positive_results_and_uncertainty_buffer(self):
        baseline={'net_bps':-10}
        trial=dict(closed=19,net=2,net_bps=5,mean_trade_bps=5,standard_error_bps=1)
        self.assertEqual(evaluate_trial(baseline,trial,100000)[0],'evaluating')
        trial['closed']=20
        self.assertEqual(evaluate_trial(baseline,trial,100000)[0],'retained')
        trial['standard_error_bps']=4
        self.assertEqual(evaluate_trial(baseline,trial,100000)[0],'evaluating')
        self.assertEqual(evaluate_trial(baseline,trial,7200000)[0],'rollback')
        trial.update(net=-.1,net_bps=-5)
        self.assertEqual(evaluate_trial(baseline,trial,100000)[0],'evaluating')
        trial.update(net=-2,net_bps=-13)
        self.assertEqual(evaluate_trial(baseline,trial,100000)[0],'rollback')
        trial.update(closed=2,net=-5)
        self.assertEqual(evaluate_trial(baseline,trial,100000)[0],'rollback')


if __name__=='__main__':unittest.main()
