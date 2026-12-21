"""Read-only loss audit and recorded-quote export. No policy writes or AI calls."""
import argparse
import json
import time

import psycopg2
from psycopg2.extras import RealDictCursor

from .metrics import load_evidence, loss_diagnostics, paired_trades


def export(conn):
    with conn,conn.cursor(cursor_factory=RealDictCursor) as cur:
        evidence,runtime,_=load_evidence(cur)
        if not evidence['audit']['ok']:
            raise ValueError('Accounting audit failed')
        cur.execute('SELECT * FROM fills ORDER BY id')
        trades,errors=paired_trades(cur.fetchall())
        if errors:raise ValueError('Fill pairing failed')
        # One contiguous production run avoids artificial gaps across engine restarts.
        cur.execute("SELECT run_id FROM opportunity_observations WHERE lane='production' ORDER BY time_ms DESC LIMIT 1")
        row=cur.fetchone()
        if not row:raise ValueError('No recorded quotes')
        run=row['run_id']
        cur.execute("SELECT time_ms,policy_version,payload FROM opportunity_observations WHERE lane='production' AND run_id=%s ORDER BY time_ms,id",(run,))
        quotes=[dict(r) for r in cur.fetchall()]
        cur.execute('SELECT metadata FROM schedule_experiments ORDER BY id DESC LIMIT 1')
        row=cur.fetchone();metadata=row['metadata'] if row else {}
        latest=quotes[-1]['payload']
        instrument={key:latest.get(key,metadata.get(key)) for key in ('qty_step','tick_size')}
        if any(not isinstance(v,(int,float)) or v<=0 for v in instrument.values()):
            raise ValueError('Recorded instrument precision is missing')
        if 'qty_step' not in latest and metadata.get('symbol')!=evidence['source']['symbol']:
            raise ValueError('Instrument reference symbol mismatch')
        return dict(exported_ms=int(time.time()*1000),source=evidence['source'],runtime=runtime,
                    accounting=evidence['audit'],loss_diagnostics=loss_diagnostics(trades),
                    run_id=run,instrument=instrument,quotes=quotes,
                    limitations='Quotes cover only this recorded engine run. Historical gross P&L already includes execution costs. Replay starts flat with empty skill memory, disables AI and does not reproduce the original mixed-agent account. Older audit rows lack market-status flags; those rows are identified as inferred executable snapshots.')


def main():
    argparse.ArgumentParser(description=__doc__).parse_args()
    conn=psycopg2.connect(connect_timeout=5,application_name='perplab-loss-audit')
    conn.set_session(readonly=True,isolation_level='REPEATABLE READ')
    try:print(json.dumps(export(conn),allow_nan=False))
    finally:conn.close()


if __name__=='__main__':main()
