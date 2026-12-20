import datetime
import http.client
import json
import threading
import unittest
import urllib.error
import urllib.request

from server import SnapshotStore, agent_performance, encode, make_server, public_supervisor_state


class AttributionTest(unittest.TestCase):
    def test_latency_exposes_summaries_without_raw_rolling_samples(self):
        state={'status':'evaluating','latency':{'execution':{'last_ms':2,'count':2,'_samples_ms':[1,2]}}}
        result=public_supervisor_state(state)
        self.assertEqual(result['latency']['execution'],{'last_ms':2,'count':2})
        self.assertEqual(state['latency']['execution']['_samples_ms'],[1,2])
        self.assertEqual(public_supervisor_state({})['latency'],{})

    def test_ai_trade_with_deterministic_exit_is_not_double_counted(self):
        grouped = [dict(entry_agent='deterministic', entries=3, closed=2, wins=1, losses=1, breakeven=0, net_pnl=6., fees=.8, gross_profit=10., gross_loss=4.),
                   dict(entry_agent='ai', entries=1, closed=1, wins=0, losses=1, breakeven=0, net_pnl=-3., fees=.2, gross_profit=0., gross_loss=3.)]
        rows = agent_performance(grouped, [dict(decision_agent='deterministic', exits_decided=3)],
                                 dict(side=1, equity=10002., balance=10000.), dict(kind='open', entry_agent='deterministic'))
        det, ai = rows
        self.assertEqual(det['net_pnl'], 6)
        self.assertEqual(ai['net_pnl'], -3)
        self.assertEqual(det['exits_decided'], 3)
        self.assertEqual(ai['exits_decided'], 0)
        self.assertEqual(det['win_rate'], .5)
        self.assertEqual(det['avg_net_pnl'], 3)
        self.assertEqual(det['profit_factor'], 2.5)
        self.assertEqual(det['unrealized_pnl'], 2)
        self.assertEqual(ai['unrealized_pnl'], 0)
        self.assertEqual(sum(r['net_pnl'] for r in rows), 3)

    def test_no_trades_has_no_invented_win_rate(self):
        rows = agent_performance([], [], None, None)
        self.assertEqual(len(rows), 2)
        for row in rows:
            self.assertEqual(row['entries'], 0)
            self.assertIsNone(row['win_rate'])
            self.assertIsNone(row['avg_net_pnl'])

    def test_unattributed_history_is_visible(self):
        rows = agent_performance([dict(entry_agent='unknown', entries=1, closed=1, net_pnl=-2)],
                                 [dict(decision_agent='unknown', exits_decided=1)], None, None)
        self.assertEqual(rows[-1]['label'], 'Unattributed')
        self.assertEqual(sum(row['net_pnl'] for row in rows), -2)

    def test_ai_open_position_ownership(self):
        rows = agent_performance([dict(entry_agent='ai', entries=1)], [],
                                 dict(side=-1, equity=9999.5, balance=10000.), dict(kind='open', entry_agent='ai'))
        self.assertEqual(rows[1]['open_positions'], 1)
        self.assertEqual(rows[1]['unrealized_pnl'], -.5)
        self.assertEqual(rows[0]['open_positions'], 0)


class DashboardHTTPTest(unittest.TestCase):
    def setUp(self):
        self.store = SnapshotStore()
        self.server = make_server(self.store, ('127.0.0.1', 0))
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.base = 'http://127.0.0.1:'+str(self.server.server_port)

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()

    def test_waiting_snapshot_does_not_invent_account(self):
        with urllib.request.urlopen(self.base+'/api/snapshot') as response:
            data = json.load(response)
            self.assertFalse(data['database_ok'])
            self.assertIsNone(data['last_success_ms'])
            self.assertNotIn('account', data)

    def test_health_requires_database_snapshot(self):
        with self.assertRaises(urllib.error.HTTPError) as error:
            urllib.request.urlopen(self.base+'/healthz')
        self.assertEqual(error.exception.code, 503)

    def test_static_and_security_headers(self):
        with urllib.request.urlopen(self.base+'/') as response:
            self.assertIn('System overview', response.read().decode())
            self.assertEqual(response.headers['X-Frame-Options'], 'DENY')
            self.assertIn("script-src 'self'", response.headers['Content-Security-Policy'])
        for path in ['/../server.py', '/.env', '/api/trade', '/static/../../.env']:
            with self.subTest(path=path), self.assertRaises(urllib.error.HTTPError) as error:
                urllib.request.urlopen(self.base+path)
            self.assertEqual(error.exception.code, 404)

    def test_no_mutation_endpoint(self):
        request = urllib.request.Request(self.base+'/api/snapshot', data=b'{}', method='POST')
        with self.assertRaises(urllib.error.HTTPError) as error:
            urllib.request.urlopen(request)
        self.assertEqual(error.exception.code, 501)

    def test_event_stream_and_dates(self):
        with self.store.lock:
            self.store.data = {'account': {'updated_at': datetime.datetime(2026, 12, 20, tzinfo=datetime.timezone.utc)}}
        connection = http.client.HTTPConnection('127.0.0.1', self.server.server_port, timeout=3)
        connection.request('GET', '/api/events')
        response = connection.getresponse()
        self.assertEqual(response.status, 200)
        self.assertTrue(response.headers['Content-Type'].startswith('text/event-stream'))
        self.assertEqual(response.readline(), b'retry: 3000\n')
        response.readline()
        self.assertEqual(response.readline(), b'event: snapshot\n')
        data = json.loads(response.readline().decode().removeprefix('data: '))
        self.assertEqual(data['account']['updated_at'], '2026-12-20T00:00:00+00:00')
        response.close()
        connection.close()

    def test_reject_nonfinite_json(self):
        with self.assertRaises(ValueError):
            encode({'equity': float('nan')})


if __name__ == '__main__':
    unittest.main()
