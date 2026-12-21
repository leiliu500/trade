"""Versioned operator paper trials and restore. Stop the supervisor before running."""
import argparse
import time

import psycopg2
from psycopg2.extras import RealDictCursor, Json

from .reviewer import publish, write_state
from .metrics import load_evidence, summarize
from .policy import validate, validate_review


def trial_cost_gate(conn, expected_version, lock_id=731846923):
    with conn, conn.cursor(cursor_factory=RealDictCursor) as cur:
        cur.execute('SELECT pg_try_advisory_xact_lock(%s) AS locked',(lock_id,))
        if not cur.fetchone()['locked']:
            raise RuntimeError('Stop the supervisor before requesting a manual trial')
        evidence,runtime,trades=load_evidence(cur)
        now=int(time.time()*1000)
        if (runtime.get('policy_version')!=expected_version or not evidence['audit']['ok'] or evidence['account_halted']
                or now-evidence['market_time_ms']>15000 or evidence['source']['source']!='kraken-unified-ws-paper'):
            raise ValueError('Expected healthy paper policy no longer matches')
        current=validate(runtime['effective_policy'])
        det=evidence['loss_diagnostics']['deterministic']
        if not current['config']['deterministic'] or current['config']['deterministic_cost_gate'] or det['closed']<20 or det['net']>=0:
            raise ValueError('Cost trial requires an unfiltered deterministic agent and twenty recent losing-on-aggregate trades')
        candidate=validate(current);candidate['config']['deterministic_cost_gate']=True
        candidate['lesson']=f"Recent deterministic sample: {det['closed']} closed, net ${det['net']:.6f}, fees ${det['fees']:.6f}. Observational paper evidence; cost filtering has not established profitable alpha."
        summary='Operator-requested paper trial: deterministic entries require cost coverage, price confirmation, and no strong opposing book pressure.'
        review=validate_review(dict(action='trial',summary=summary,policy=candidate),current)
        cur.execute('SELECT payload FROM supervisor_state WHERE id=1')
        row=cur.fetchone();state=row['payload'] if row else {}
        cur.execute('SELECT version FROM policy_control WHERE id=1')
        if cur.fetchone()['version']!=expected_version:
            raise ValueError('A policy application is pending; wait until it completes')
        active=state.get('active')
        if active:
            if active.get('rollback_version'):
                raise ValueError('Wait for the pending rollback')
            metrics=summarize([t for t in trades if t['version']==active['version']])
            cur.execute("UPDATE supervisor_reviews SET status='operator_superseded',evaluation=%s WHERE id=%s",
                        (Json(dict(summary='Operator requested a different cost-filter hypothesis; prior trial is not retained.',trial=metrics)),active['review_id']))
            cur.execute("UPDATE policy_versions SET status='operator_superseded' WHERE id=%s",(active['version'],))
        cur.execute('INSERT INTO supervisor_reviews(status,summary,metrics,proposal) VALUES(%s,%s,%s,%s) RETURNING id',
                    ('awaiting_application',summary,Json(evidence),Json(review)))
        review_id=cur.fetchone()['id']
        version=publish(cur,expected_version,candidate,summary,'trial')
        cur.execute('UPDATE supervisor_reviews SET policy_version=%s WHERE id=%s',(version,review_id))
        cur.execute('INSERT INTO supervisor_memory(review_id,lesson,evidence) VALUES(%s,%s,%s)',
                    (review_id,candidate['lesson'],Json(evidence['loss_diagnostics'])))
        state.update(status='awaiting_application',summary=summary,observed_ms=now,last_review_ms=now,last_change_ms=now,
                     active=dict(version=version,review_id=review_id,parent_version=expected_version,parent_policy=current,
                                 baseline=evidence['recent'],created_ms=now,deterministic_cost_trial=True),trial=summarize([]))
        write_state(cur,state)
    return version


def restore_baseline(conn, lock_id=731846923):
    with conn, conn.cursor(cursor_factory=RealDictCursor) as cur:
        cur.execute('SELECT pg_try_advisory_xact_lock(%s) AS locked',(lock_id,))
        if not cur.fetchone()['locked']:
            raise RuntimeError('Stop the supervisor service before requesting a manual restore')
        cur.execute('SELECT payload FROM supervisor_state WHERE id=1')
        row=cur.fetchone();state=row['payload'] if row else {}
        cur.execute('SELECT payload FROM policy_versions WHERE id=0')
        baseline=cur.fetchone()['payload']
        cur.execute('SELECT payload FROM runtime WHERE id=1')
        parent=cur.fetchone()['payload'].get('policy_version',0)
        version=publish(cur,parent,baseline,'Operator requested original baseline policy','manual_restore')
        if state.get('active'):
            cur.execute("UPDATE supervisor_reviews SET status='operator_rollback' WHERE id=%s",(state['active']['review_id'],))
            cur.execute("UPDATE policy_versions SET status='operator_rollback' WHERE id=%s",(state['active']['version'],))
        now=int(time.time()*1000)
        state.update(active=None,status='manual_restore',summary='Original baseline requested by operator; engine applies while flat',
                     last_change_ms=now,last_review_ms=now,observed_ms=now)
        write_state(cur,state)
    return version


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=['restore-baseline','trial-deterministic-cost-gate'])
    parser.add_argument('--expected-version',type=int)
    args=parser.parse_args()
    if args.action=='trial-deterministic-cost-gate' and args.expected_version is None:
        parser.error('--expected-version is required for a cost-gate trial')
    conn=psycopg2.connect(connect_timeout=5,application_name='perplab-policy-operator')
    try:
        version=restore_baseline(conn) if args.action=='restore-baseline' else trial_cost_gate(conn,args.expected_version)
        print(f'{args.action} requested as policy v{version}; application waits for a flat position.')
    finally:
        conn.close()


if __name__=='__main__':main()
