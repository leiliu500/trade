"""Read-only, cached PostgreSQL dashboard. No trading or configuration endpoints."""
import csv
import datetime
import io
import json
import os
from pathlib import Path
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlsplit

import psycopg2
from psycopg2.extras import RealDictCursor
from supervisor.experiments import build_report

STATIC = Path(__file__).parent / 'static'
INTERVAL = 2
AGENT_LABELS = {'deterministic': 'Deterministic Agent', 'ai': 'AI Agent', 'unknown': 'Unattributed'}
FILL_COLUMNS = "id,time_ms,kind,side,skill,price,qty,fee,net,reason,entry_agent,decision_agent,CASE WHEN kind='close' THEN decision_agent END AS exit_agent,ai_influence,policy_version"
PERFORMANCE_SQL = """SELECT entry_agent,
    count(*) FILTER (WHERE kind='open') AS entries,
    count(*) FILTER (WHERE kind='close') AS closed,
    count(*) FILTER (WHERE kind='close' AND net>0) AS wins,
    count(*) FILTER (WHERE kind='close' AND net<0) AS losses,
    count(*) FILTER (WHERE kind='close' AND net=0) AS breakeven,
    coalesce(sum(net) FILTER (WHERE kind='close'),0) AS net_pnl,
    coalesce(sum(fee),0) AS fees,
    coalesce(sum(net) FILTER (WHERE kind='close' AND net>0),0) AS gross_profit,
    -coalesce(sum(net) FILTER (WHERE kind='close' AND net<0),0) AS gross_loss
    FROM fills GROUP BY entry_agent"""


def agent_performance(grouped, exit_groups, account, latest_fill):
    """Attribute trade results once, to entry ownership, and count exit decisions separately."""
    groups = {row['entry_agent']: row for row in grouped}
    exits = {row['decision_agent']: row['exits_decided'] for row in exit_groups}
    owners = ['deterministic', 'ai'] + (['unknown'] if 'unknown' in groups or 'unknown' in exits else [])
    result = []
    for owner in owners:
        row = dict.fromkeys(['entries', 'closed', 'wins', 'losses', 'breakeven', 'net_pnl', 'fees', 'gross_profit', 'gross_loss'], 0)
        row.update(groups.get(owner, {}))
        row.update(agent=owner, label=AGENT_LABELS[owner], exits_decided=exits.get(owner, 0),
                   win_rate=row['wins']/row['closed'] if row['closed'] else None,
                   avg_net_pnl=row['net_pnl']/row['closed'] if row['closed'] else None,
                   profit_factor=row['gross_profit']/row['gross_loss'] if row['gross_loss'] else None)
        owns_position = bool(account and account['side'] and latest_fill and latest_fill['kind']=='open' and latest_fill['entry_agent']==owner)
        row['open_positions'] = int(owns_position)
        row['unrealized_pnl'] = account['equity']-account['balance'] if owns_position else 0
        result.append(row)
    return result


def connect():
    conn = psycopg2.connect(connect_timeout=3, application_name='perplab-dashboard',
                            options='-c statement_timeout=3000 -c default_transaction_read_only=on')
    conn.set_session(readonly=True, isolation_level='REPEATABLE READ')
    return conn


def public_supervisor_state(state):
    result=dict(state)
    result['latency']={key: {name: value for name,value in stats.items() if not name.startswith('_')}
                       for key,stats in state.get('latency',{}).items()}
    return result


def read_snapshot(conn):
    with conn, conn.cursor(cursor_factory=RealDictCursor) as cur:
        cur.execute('SELECT symbol,source,initial_balance FROM identity WHERE id=1')
        identity = cur.fetchone()
        cur.execute('SELECT * FROM account WHERE id=1')
        account = cur.fetchone()
        cur.execute('SELECT payload FROM runtime WHERE id=1')
        runtime = cur.fetchone()
        cur.execute('SELECT '+FILL_COLUMNS+' FROM fills ORDER BY id DESC LIMIT 100')
        fills = cur.fetchall()
        cur.execute("SELECT count(*) FILTER (WHERE kind='close') AS closed, count(*) FILTER (WHERE kind='close' AND net>0) AS wins, coalesce(sum(price*qty),0) AS volume FROM fills")
        stats = cur.fetchone()
        cur.execute(PERFORMANCE_SQL)
        performance_groups = cur.fetchall()
        cur.execute("SELECT decision_agent,count(*) AS exits_decided FROM fills WHERE kind='close' GROUP BY decision_agent")
        exit_groups = cur.fetchall()
        cur.execute('''WITH recent AS (SELECT id,time_ms,equity FROM decisions ORDER BY id DESC LIMIT 5000),
                       points AS (SELECT DISTINCT ON (time_ms/10000) time_ms,equity FROM recent
                                  ORDER BY time_ms/10000 DESC,id DESC LIMIT 360)
                       SELECT time_ms,equity FROM points ORDER BY time_ms''')
        history = cur.fetchall()
        cur.execute('''SELECT d.time_ms,d.reason,d.kind,d.decision_ns,f.entry_agent,f.decision_agent
                       FROM (SELECT * FROM decisions ORDER BY id DESC LIMIT 12) d
                       LEFT JOIN fills f ON f.time_ms=d.time_ms AND
                         ((d.kind=1 AND f.kind='open') OR (d.kind=2 AND f.kind='close')) ORDER BY d.id DESC''')
        decisions = cur.fetchall()
        cur.execute('SELECT updated_at,payload FROM supervisor_state WHERE id=1')
        supervisor = cur.fetchone()
        cur.execute('SELECT id,created_at,status,summary,policy_version,evaluation FROM supervisor_reviews ORDER BY id DESC LIMIT 6')
        reviews = cur.fetchall()
        cur.execute('''SELECT v.id,v.parent_id,v.status,v.summary,v.payload,a.status AS application_status,a.applied_at,
                       CASE WHEN a.status='applied' THEN greatest(0,extract(epoch FROM (a.applied_at-v.created_at))*1000)::double precision END AS application_latency_ms
                       FROM policy_control c JOIN policy_versions v ON v.id=c.version
                       LEFT JOIN policy_applications a ON a.version=v.id WHERE c.id=1''')
        policy = cur.fetchone()
        cur.execute('SELECT count(*) AS count FROM supervisor_memory')
        memories = cur.fetchone()['count']
        experiment=build_report(cur,runtime['payload'] if runtime else {})
        cur.execute('''SELECT payload->>'gate' AS gate,payload->>'ai_state' AS ai_state,count(*) AS observations,
                       avg((payload->>'ai_age_ms')::double precision) AS mean_advice_age_ms
                       FROM opportunity_observations WHERE lane='production' AND time_ms>=extract(epoch FROM now()-interval '15 minutes')*1000
                       GROUP BY payload->>'gate',payload->>'ai_state' ORDER BY observations DESC LIMIT 20''')
        opportunity_groups=cur.fetchall()
        cur.execute('''SELECT time_ms,policy_version,payload FROM opportunity_observations WHERE lane='production' ORDER BY time_ms DESC LIMIT 8''')
        opportunity_recent=cur.fetchall()
        cur.execute('''SELECT request_id,policy_version,completed_ms,payload FROM ai_request_audit WHERE lane='production' ORDER BY completed_ms DESC LIMIT 6''')
        request_recent=cur.fetchall()
    return dict(identity=identity, account=account, runtime=runtime['payload'] if runtime else {},
                fills=fills, stats=stats, history=history, decisions=decisions,
                opportunity_audit=dict(groups=opportunity_groups,recent=opportunity_recent,requests=request_recent),schedule_experiment=experiment,
                supervisor=dict(state=public_supervisor_state(supervisor['payload']) if supervisor else {}, updated_at=supervisor['updated_at'] if supervisor else None,
                                reviews=reviews, requested_policy=policy, memories=memories),
                agent_performance=agent_performance(performance_groups, exit_groups, account, fills[0] if fills else None))


class SnapshotStore:
    def __init__(self):
        self.lock = threading.Lock()
        self.data = {}
        self.last_success_ms = None
        self.error = 'Waiting for the first database snapshot.'

    def get(self):
        with self.lock:
            return dict(self.data, server_ms=int(time.time()*1000),
                        database_ok=self.error is None, error=self.error,
                        last_success_ms=self.last_success_ms)

    def update_loop(self):
        conn = None
        while True:
            started = time.monotonic()
            try:
                if conn is None or conn.closed:
                    conn = connect()
                data = read_snapshot(conn)
                with self.lock:
                    self.data = data
                    self.last_success_ms = int(time.time()*1000)
                    self.error = None
            except Exception:
                if conn is not None:
                    conn.close()
                conn = None
                with self.lock:
                    self.error = 'Database unavailable. Displaying the last received snapshot.'
            time.sleep(max(.1, INTERVAL-(time.monotonic()-started)))


def encode(data):
    def default(value):
        if isinstance(value, (datetime.datetime, datetime.date)):
            return value.isoformat()
        raise TypeError('Unsupported snapshot value')
    return json.dumps(data, default=default, allow_nan=False, separators=(',', ':')).encode()


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, fmt, *args):
        # Do not log request URLs, query strings, headers, or database credentials.
        pass

    def response_headers(self, status, content_type, length=None):
        self.send_response(status)
        self.send_header('Content-Type', content_type)
        self.send_header('Cache-Control', 'no-store')
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.send_header('X-Frame-Options', 'DENY')
        self.send_header('Referrer-Policy', 'no-referrer')
        self.send_header('Content-Security-Policy', "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'")
        if length is not None:
            self.send_header('Content-Length', str(length))

    def reply(self, status, body, content_type='application/json; charset=utf-8'):
        self.response_headers(status, content_type, len(body))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path = urlsplit(self.path).path
        if path == '/api/snapshot':
            return self.reply(200, encode(self.server.store.get()))
        if path == '/healthz':
            data = self.server.store.get()
            healthy = data['database_ok'] and data['last_success_ms'] is not None and data['server_ms']-data['last_success_ms'] < 10000
            return self.reply(200 if healthy else 503, encode({'ok': bool(healthy)}))
        if path == '/api/events':
            if not self.server.stream_slots.acquire(blocking=False):
                return self.reply(503, encode({'error': 'Too many dashboard connections.'}))
            try:
                self.connection.settimeout(10)
                self.response_headers(200, 'text/event-stream; charset=utf-8')
                self.send_header('X-Accel-Buffering', 'no')
                self.end_headers()
                self.wfile.write(b'retry: 3000\n\n')
                while True:
                    self.wfile.write(b'event: snapshot\ndata: '+encode(self.server.store.get())+b'\n\n')
                    self.wfile.flush()
                    time.sleep(INTERVAL)
            except (BrokenPipeError, ConnectionResetError, TimeoutError):
                pass
            finally:
                self.server.stream_slots.release()
            return
        if path in ('/api/fills.csv','/api/opportunities.csv'):
            conn = None
            try:
                conn = connect()
                with conn, conn.cursor() as cur:
                    if path=='/api/fills.csv':
                        cur.execute('SELECT '+FILL_COLUMNS+' FROM fills ORDER BY id DESC LIMIT 1000')
                    else:
                        cur.execute('''SELECT run_id,time_ms,policy_version,payload->>'gate' AS entry_gate,
                            payload->>'ai_state' AS ai_state,payload->>'ai_request_id' AS ai_request_id,
                            payload->>'ai_input_ms' AS ai_input_ms,payload->>'ai_started_ms' AS ai_started_ms,
                            payload->>'ai_completed_ms' AS ai_completed_ms,payload->>'ai_age_ms' AS ai_age_ms,
                            payload->>'det_side' AS deterministic_side,payload->>'ai_side' AS ai_side,
                            payload->>'ai_confidence' AS ai_confidence,payload->>'engine_reason' AS engine_reason,
                            payload->>'bid' AS bid,payload->>'ask' AS ask,payload->>'position_before' AS position_before
                            FROM opportunity_observations WHERE lane='production' ORDER BY time_ms DESC LIMIT 1000''')
                    output = io.StringIO()
                    writer = csv.writer(output)
                    writer.writerow([col.name for col in cur.description])
                    writer.writerows(cur.fetchall())
                body = output.getvalue().encode()
                self.response_headers(200, 'text/csv; charset=utf-8', len(body))
                filename='perplab-fills.csv' if path=='/api/fills.csv' else 'perplab-opportunities.csv'
                self.send_header('Content-Disposition', 'attachment; filename="'+filename+'"')
                self.end_headers()
                self.wfile.write(body)
            except psycopg2.Error:
                self.reply(503, encode({'error': 'Trade export is temporarily unavailable.'}))
            finally:
                if conn is not None:
                    conn.close()
            return
        assets = {'/': ('index.html', 'text/html'), '/app.js': ('app.js', 'text/javascript'),
                  '/style.css': ('style.css', 'text/css'), '/favicon.svg': ('favicon.svg', 'image/svg+xml')}
        if path not in assets:
            return self.reply(404, encode({'error': 'Not found.'}))
        filename, content_type = assets[path]
        return self.reply(200, (STATIC/filename).read_bytes(), content_type+'; charset=utf-8')


def make_server(store, address=('0.0.0.0', 8080)):
    server = ThreadingHTTPServer(address, Handler)
    server.daemon_threads = True
    server.store = store
    server.stream_slots = threading.BoundedSemaphore(16)
    return server


if __name__ == '__main__':
    store = SnapshotStore()
    threading.Thread(target=store.update_loop, daemon=True).start()
    print('PerpLab dashboard listening on :8080 (read-only)', flush=True)
    make_server(store).serve_forever()
