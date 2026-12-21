"""Deterministic evaluation of isolated forward schedule comparisons."""
import copy
import math

from .metrics import paired_trades, summarize

RISK_KEYS=('order_usd','leverage','stop_bps','take_bps','fee_bps','slippage_bps','max_drawdown',
           'daily_loss','initial_balance','risk_fraction','max_depth_fraction','max_spread_bps',
           'ai_interval_ms','ai_ttl_ms','ai_timeout_ms')


def verdict(run, lanes, runtime, complete_quotes):
    reasons=[]
    if run['status']!='completed':reasons.append('Forward experiment is not complete')
    if run['parent_policy']!=runtime.get('policy_version'):reasons.append('Production policy changed; a new comparison is required')
    if any(run['metadata'].get(key)!=runtime.get(key) for key in RISK_KEYS) or run['metadata'].get('model')!=runtime.get('ai_model'):
        reasons.append('Risk, execution, model, or timing settings differ from the experiment')
    if not complete_quotes:reasons.append('Paired quote coverage is incomplete')
    for name in ('baseline','event'):
        lane=lanes.get(name,{})
        if lane.get('closed',0)<20:reasons.append(name+': fewer than twenty closed trades')
        if not lane.get('audit_ok'):reasons.append(name+': accounting or request audit is incomplete')
        if lane.get('side',1):reasons.append(name+': position still open')
        if not lane.get('cost_complete'):reasons.append(name+': API cost estimate is incomplete')
        if lane.get('failures',1):reasons.append(name+': failed AI requests make the comparison inconclusive')
        if lane.get('requests',0)<20:reasons.append(name+': fewer than twenty AI requests')
    base,event=lanes.get('baseline',{}),lanes.get('event',{})
    if event.get('api_usage',{}).get('event_requests',0)==0:reasons.append('The event trigger has not been exercised')
    baseline_age=base.get('signal_observations',{}).get('mean_advice_age_ms')
    event_age=event.get('signal_observations',{}).get('mean_advice_age_ms')
    if baseline_age is None or event_age is None or event_age>=baseline_age*.9:
        reasons.append('Event scheduling has not reduced mean advice age by at least ten percent')
    if event.get('all_in_net') is None or event['all_in_net']<=0:reasons.append('Event schedule is not profitable after trading and estimated API costs')
    if base.get('all_in_bps') is None or event.get('all_in_bps') is None or event['all_in_bps']<=base['all_in_bps']+2:
        reasons.append('Event schedule has not improved cost-inclusive return by two basis points')
    if event.get('net_bps_lower_buffer') is None or event['net_bps_lower_buffer']<=0:
        reasons.append('Event schedule has not cleared the uncertainty buffer')
    if event.get('max_drawdown_usd',math.inf)>base.get('max_drawdown_usd',0)+.05:
        reasons.append('Event schedule increased observed trading drawdown')
    return dict(eligible=not reasons,reasons=reasons,
                interpretation='Sequential ticks are shared, but model samples and portfolio paths differ. This is a paper comparison, not proof of causality or future profit.')


def build_report(cur,runtime):
    cur.execute('SELECT * FROM schedule_experiments ORDER BY id DESC LIMIT 1')
    row=cur.fetchone()
    if not row:return None
    run=dict(row);run_id=run['id'];audit_id=f'experiment-{run_id}'
    cur.execute('SELECT lane,summary FROM schedule_lanes WHERE run_id=%s',(run_id,))
    summaries={r['lane']:r['summary'] for r in cur.fetchall()}
    cur.execute('SELECT * FROM schedule_fills WHERE run_id=%s ORDER BY id',(run_id,))
    fills=list(cur.fetchall())
    cur.execute('''SELECT lane,count(*) AS recorded_requests,
                   count(*) FILTER(WHERE payload->>'valid'='false') AS recorded_failures,
                   count(*) FILTER(WHERE payload->>'trigger'='signal_change') AS event_requests,
                   count(*) FILTER(WHERE payload->>'estimated_api_usd' IS NULL) AS unknown_costs,
                   coalesce(sum((payload->>'estimated_api_usd')::double precision),0) AS api_usd,
                   coalesce(sum((payload->>'input_tokens')::bigint),0)::bigint AS input_tokens,
                   coalesce(sum((payload->>'output_tokens')::bigint),0)::bigint AS output_tokens,
                   avg((payload->>'duration_ms')::double precision) AS mean_response_ms
                   FROM ai_request_audit WHERE run_id=%s GROUP BY lane''',(audit_id,))
    costs={r['lane']:dict(r) for r in cur.fetchall()}
    cur.execute('''SELECT lane,count(*) AS observations,min(time_ms) AS first_ms,max(time_ms) AS last_ms,
                   avg((payload->>'ai_age_ms')::double precision) AS mean_advice_age_ms,
                   count(*) FILTER(WHERE payload->>'ai_state'='expired') AS stale_observations,
                   count(*) FILTER(WHERE payload->>'ai_state' IN ('pending','unavailable','lookup_busy')) AS unavailable_observations
                   FROM opportunity_observations WHERE run_id=%s GROUP BY lane''',(audit_id,))
    coverage={r['lane']:dict(r) for r in cur.fetchall()}
    lanes={}
    for name,summary in summaries.items():
        lane_fills=[dict(f,policy_version=0,skill='not_recorded') for f in fills if f['lane']==name]
        trades,errors=paired_trades(lane_fills)
        metrics=summarize(trades);cost=costs.get(name,{})
        api_usd=cost.get('api_usd',0)
        complete=cost.get('recorded_requests',0)==summary.get('requests',0) and cost.get('unknown_costs',0)==0 and not summary.get('audit_dropped',0)
        net=metrics['net']-api_usd if complete else None
        audit_ok=(not errors and metrics['closed']==summary['closed'] and abs(metrics['net']-summary['realized_net'])<1e-7
                  and sum(f['kind']=='open' for f in lane_fills)==summary['entries']
                  and abs(sum(f['fee'] for f in lane_fills)-summary['fees'])<1e-7
                  and abs(run['metadata']['initial_balance']+metrics['gross']-summary['fees']-summary['funding']-summary['balance'])<1e-7
                  and summary['entries']-summary['closed']==int(bool(summary['side']))
                  and cost.get('recorded_failures',0)==summary.get('failures',0)
                  and complete)
        # Allocate measured API cost evenly across completed trades for this uncertainty diagnostic.
        api_mean_bps=api_usd/len(trades)*sum(10000/t['notional'] for t in trades)/len(trades) if trades else 0
        lower=(metrics['mean_trade_bps']-api_mean_bps-2*metrics['standard_error_bps']) if complete and metrics['standard_error_bps'] is not None else None
        lanes[name]=dict(summary,**metrics,api_usd=api_usd,cost_complete=complete,audit_ok=audit_ok,
                         all_in_net=net,all_in_bps=net/metrics['notional']*10000 if net is not None and metrics['notional'] else None,
                         net_bps_lower_buffer=lower,api_usage=cost,signal_observations=coverage.get(name,{}))
    quote_keys=('observations','first_ms','last_ms')
    complete_quotes=bool(coverage.get('baseline',{}).get('observations')) and all(coverage.get('baseline',{}).get(k)==coverage.get('event',{}).get(k) for k in quote_keys)
    return dict(id=run_id,status=run['status'],parent_policy=run['parent_policy'],started_at=run['started_at'],updated_at=run['updated_at'],
                metadata=run['metadata'],finish_reason=(run.get('result') or {}).get('finish_reason'),lanes=lanes,
                assessment=verdict(run,lanes,runtime,complete_quotes))


def proposal(report,current):
    if not report or not report['assessment']['eligible'] or current['config'].get('ai_event_driven',False):return None
    policy=copy.deepcopy(current);policy['config']['ai_event_driven']=True
    policy['lesson']=f"Paired paper schedule experiment {report['id']} met the cost-inclusive validation gates. This is limited forward evidence, not proof of future profitability."
    return dict(action='trial',summary=f"Trial event-triggered AI updates after paired experiment {report['id']} cleared cost, sample, drawdown, and uncertainty gates.",policy=policy)
