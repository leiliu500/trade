"""Run inside the supervisor container. Fixtures use connection-local TEMP tables only."""
import datetime
import time
import unittest

import psycopg2
from psycopg2.extras import Json

from supervisor.reviewer import run_cycle
from supervisor.control import restore_baseline
from test_supervisor import baseline_policy


SCHEMA = '''
CREATE TEMP TABLE identity(id integer, symbol text,source text,initial_balance double precision);
CREATE TEMP TABLE account(id integer,entries bigint,exits bigint,realized_net double precision,fees double precision,side integer,halted boolean,market_time_ms bigint,balance double precision,funding double precision);
CREATE TEMP TABLE runtime(id integer,payload jsonb);
CREATE TEMP TABLE fills(id bigserial primary key,time_ms bigint,kind text,side integer,skill text,entry_agent text,policy_version bigint,price double precision,qty double precision,fee double precision,net double precision,reason text);
CREATE TEMP TABLE policy_versions(id bigserial primary key,created_at timestamptz default now(),parent_id bigint,status text,payload jsonb,summary text);
CREATE TEMP TABLE policy_control(id integer primary key,version bigint,updated_at timestamptz default now());
CREATE TEMP TABLE policy_applications(version bigint primary key,applied_at timestamptz default now(),status text,message text);
CREATE TEMP TABLE supervisor_reviews(id bigserial primary key,created_at timestamptz default now(),status text,summary text,metrics jsonb,proposal jsonb,policy_version bigint,evaluation jsonb);
CREATE TEMP TABLE supervisor_memory(id bigserial primary key,created_at timestamptz default now(),review_id bigint,lesson text,evidence jsonb);
CREATE TEMP TABLE supervisor_state(id integer primary key,updated_at timestamptz default now(),payload jsonb);
INSERT INTO identity VALUES(1,'PF_XBTUSD','kraken-unified-ws-paper',10000);
INSERT INTO account VALUES(1,0,0,0,0,0,false,0,10000,0);
INSERT INTO policy_control(id,version) VALUES(1,0);
'''


class LifecycleTests(unittest.TestCase):
    def setUp(self):
        self.conn=psycopg2.connect(connect_timeout=5)
        self.conn.set_session(isolation_level='REPEATABLE READ')
        self.policy=baseline_policy()
        self.calls=0
        with self.conn,self.conn.cursor() as cur:
            cur.execute(SCHEMA)
            cur.execute('INSERT INTO runtime VALUES(1,%s)',(Json(dict(policy_version=0,effective_policy=self.policy)),))
            cur.execute("INSERT INTO policy_versions(id,parent_id,status,payload,summary) VALUES(0,0,'baseline',%s,'Original')",(Json(self.policy),))
        self.add_trades(30,0,-.1)

    def tearDown(self):self.conn.close()

    def add_trades(self,count,version,net):
        now=int(time.time()*1000)
        with self.conn,self.conn.cursor() as cur:
            for index in range(count):
                for kind,side,stamp,fee,pnl in [('open',1,now-60000,.05,0),('close',-1,now,.05,net)]:
                    cur.execute("INSERT INTO fills(time_ms,kind,side,skill,entry_agent,policy_version,price,qty,fee,net,reason) VALUES(%s,%s,%s,'ai','ai',%s,100,1,%s,%s,%s)",
                                (stamp,kind,side,version,fee,pnl,'agent_entry' if kind=='open' else 'time_exit'))
            cur.execute('UPDATE account SET entries=entries+%s,exits=exits+%s,realized_net=realized_net+%s,fees=fees+%s,market_time_ms=%s',
                        (count,count,count*net,count*.1,now))
            cur.execute('UPDATE account SET balance=balance+%s,funding=funding+%s',(count*net,count*(-.1-net)))

    def review(self,evidence,policy,memories):
        self.calls+=1
        candidate=baseline_policy();candidate['config']['max_hold_ms']=180000
        candidate['lesson']='30 baseline trades lost after costs. Longer holds are an unproven hypothesis.'
        return dict(action='trial',summary='Test longer holding time against fee drag.',policy=candidate),{}

    def cycle(self):return run_cycle(self.conn,self.review)

    def ack(self,version,age_seconds=0,status='applied'):
        stamp=datetime.datetime.now(datetime.timezone.utc)-datetime.timedelta(seconds=age_seconds)
        with self.conn,self.conn.cursor() as cur:
            cur.execute('INSERT INTO policy_applications(version,status,applied_at) VALUES(%s,%s,%s)',(version,status,stamp))
            if status=='applied':
                cur.execute("UPDATE runtime SET payload=jsonb_set(payload,'{policy_version}',%s::jsonb)",(str(version),))

    def test_trial_restart_evaluation_and_rollback(self):
        state=self.cycle();version=state['active']['version']
        self.assertEqual(state['latency']['decision']['count'],1)
        self.assertEqual(state['latency']['execution']['count'],1)
        self.assertGreaterEqual(state['latency']['execution']['last_ms'],state['latency']['decision']['last_ms'])
        self.assertEqual(state['status'],'awaiting_application')
        self.assertEqual(self.cycle()['status'],'awaiting_application')
        self.assertEqual(self.calls,1)
        self.assertEqual(self.cycle()['latency']['decision']['count'],1)
        self.ack(version)
        self.assertEqual(self.cycle()['status'],'evaluating')
        self.add_trades(20,version,-.15)
        state=self.cycle()
        self.assertEqual(state['status'],'rollback_pending')
        rollback=state['active']['rollback_version']
        with self.conn,self.conn.cursor() as cur:
            cur.execute('SELECT payload FROM policy_versions WHERE id=%s',(rollback,))
            self.assertEqual(cur.fetchone()[0],self.policy)
        self.ack(rollback)
        state=self.cycle()
        self.assertEqual(state['status'],'rolled_back')
        self.assertIsNone(state['active'])
        self.assertEqual(self.calls,1)

    def test_retention_is_persisted(self):
        state=self.cycle();version=state['active']['version'];self.ack(version)
        self.add_trades(20,version,.1)
        state=self.cycle()
        self.assertEqual(state['status'],'retained')
        self.assertIsNone(state['active'])
        self.assertEqual(self.cycle()['status'],'retained')
        with self.conn,self.conn.cursor() as cur:
            cur.execute('SELECT status FROM supervisor_reviews')
            self.assertEqual(cur.fetchone()[0],'retained')

    def test_inactivity_rolls_back(self):
        state=self.cycle();version=state['active']['version'];self.ack(version,1900)
        self.assertEqual(self.cycle()['status'],'rollback_pending')

    def test_rejected_policy_never_repeats(self):
        state=self.cycle();version=state['active']['version'];self.ack(version,status='rejected')
        self.assertEqual(self.cycle()['status'],'rejected')
        self.assertIsNone(self.cycle()['active'])
        self.assertEqual(self.calls,1)

    def test_unhealthy_engine_blocks_review(self):
        with self.conn,self.conn.cursor() as cur:cur.execute('UPDATE account SET realized_net=100')
        self.assertEqual(self.cycle()['status'],'audit_failed')
        self.assertEqual(self.calls,0)

    def test_invalid_model_output_does_not_publish(self):
        def bad(*args):
            review,usage=self.review(*args)
            review['policy']['config']['order_usd']=100000
            return review,usage
        state=run_cycle(self.conn,bad)
        self.assertEqual(state['status'],'review_failed')
        self.assertEqual(state['latency']['decision']['failures'],1)
        self.assertEqual(state['latency']['execution']['count'],1)
        with self.conn,self.conn.cursor() as cur:
            cur.execute('SELECT count(*) FROM policy_versions WHERE id>0')
            self.assertEqual(cur.fetchone()[0],0)

    def test_operator_restore_is_versioned_and_keeps_history(self):
        state=self.cycle();trial=state['active']['version'];self.ack(trial)
        version=restore_baseline(self.conn,lock_id=731846924)
        self.assertGreater(version,trial)
        with self.conn,self.conn.cursor() as cur:
            cur.execute('SELECT payload,status FROM policy_versions WHERE id=%s',(version,))
            payload,status=cur.fetchone()
            self.assertEqual(payload,self.policy)
            self.assertEqual(status,'manual_restore')
            cur.execute('SELECT status FROM supervisor_reviews')
            self.assertEqual(cur.fetchone()[0],'operator_rollback')
            cur.execute('SELECT count(*) FROM fills')
            self.assertEqual(cur.fetchone()[0],60)

    def test_operator_restore_requires_reviewer_lock(self):
        other=psycopg2.connect(connect_timeout=5)
        try:
            with other,other.cursor() as cur:cur.execute('SELECT pg_advisory_lock(731846924)')
            with self.assertRaises(RuntimeError):restore_baseline(self.conn,lock_id=731846924)
        finally:other.close()


if __name__=='__main__':unittest.main(verbosity=2)
