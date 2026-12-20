"""Operator-requested baseline restore. Stop the supervisor before running."""
import argparse
import time

import psycopg2
from psycopg2.extras import RealDictCursor

from .reviewer import publish, write_state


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
    parser.add_argument('action',choices=['restore-baseline'])
    parser.parse_args()
    conn=psycopg2.connect(connect_timeout=5,application_name='perplab-policy-operator')
    try:
        version=restore_baseline(conn)
        print(f'Baseline restore requested as policy v{version}; application waits for a flat position.')
    finally:
        conn.close()


if __name__=='__main__':main()
