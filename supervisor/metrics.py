"""Cost-inclusive results and accounting checks. No market prediction."""
import math


def paired_trades(fills):
    trades, errors, opened = [], 0, None
    for index, fill in enumerate(fills):
        if fill['kind'] == 'open':
            if opened is not None:
                errors += 1
            opened = fill
        elif fill['kind'] == 'close':
            if opened is None:
                errors += int(index != 0)  # A bounded window can start with a close.
                continue
            if (fill['side'] != -opened['side'] or abs(fill['qty']-opened['qty']) > 1e-10
                    or fill['entry_agent'] != opened['entry_agent'] or fill['policy_version'] != opened['policy_version']):
                errors += 1
                opened = None
                continue
            gross = opened['side']*(fill['price']-opened['price'])*fill['qty']
            fees = fill['fee']+opened['fee']
            trades.append(dict(id=fill['id'], time_ms=fill['time_ms'], agent=opened['entry_agent'], skill=opened['skill'],
                               version=opened['policy_version'], net=fill['net'], gross=gross, fees=fees,
                               funding=gross-fees-fill['net'], notional=opened['price']*opened['qty'],
                               hold_ms=fill['time_ms']-opened['time_ms'], reason=fill['reason']))
            opened = None
    return trades, errors


def summarize(trades):
    count = len(trades)
    net = sum(t['net'] for t in trades)
    notional = sum(t['notional'] for t in trades)
    returns = [t['net']/t['notional']*10000 for t in trades if t['notional'] > 0]
    mean = sum(returns)/len(returns) if returns else 0
    se = math.sqrt(sum((v-mean)**2 for v in returns)/(len(returns)-1)/len(returns)) if len(returns)>1 else None
    return dict(closed=count, wins=sum(t['net']>0 for t in trades), net=net,
                fees=sum(t['fees'] for t in trades), gross=sum(t['gross'] for t in trades),
                funding=sum(t['funding'] for t in trades), notional=notional,
                net_bps=net/notional*10000 if notional else None,
                mean_trade_bps=mean if returns else None, standard_error_bps=se,
                avg_net=net/count if count else None,
                mean_hold_ms=sum(t['hold_ms'] for t in trades)/count if count else None,
                time_exits=sum(t['reason']=='time_exit' for t in trades))


def loss_diagnostics(trades):
    """Explain realized trading outcomes without claiming predictive causality."""
    def group(rows):
        m=summarize(rows)
        m['gross_bps']=m['gross']/m['notional']*10000 if m['notional'] else None
        m['fee_bps']=m['fees']/m['notional']*10000 if m['notional'] else None
        m['funding_bps']=m['funding']/m['notional']*10000 if m['notional'] else None
        m['gross_positive_net_nonpositive']=sum(t['gross']>0 and t['net']<=0 for t in rows)
        m['time_exit_fraction']=m['time_exits']/m['closed'] if m['closed'] else None
        return m
    det=[t for t in trades if t['agent']=='deterministic']
    return dict(deterministic=group(det),
                skills={skill:group([t for t in det if t['skill']==skill]) for skill in ('pulse','recoil','explore')},
                exits={reason:group([t for t in det if t['reason']==reason]) for reason in sorted({t['reason'] for t in det})},
                interpretation='Net = execution-price gross - both fees - funding. Gross already includes spread, slippage and tick rounding. This decomposition does not prove why prices moved or establish a profitable signal.')


def evaluate_trial(baseline, trial, elapsed_ms):
    """Conservative paper promotion; sequential windows do not prove causality."""
    if trial['net'] <= -5:
        return 'rollback', 'Trial reached the fixed $5 closed-loss budget'
    if trial['closed'] >= 20:
        if trial['net_bps'] < baseline['net_bps']-2:
            return 'rollback', 'Net return per notional deteriorated versus the baseline'
        # An approximate uncertainty buffer, not a guarantee or a formal sequential test.
        if (trial['net'] > 0 and trial['net_bps'] > baseline['net_bps']+2
                and trial['mean_trade_bps']-2*(trial['standard_error_bps'] or 0) > 0):
            return 'retained', 'Positive cost-inclusive results cleared the paper retention threshold'
    if elapsed_ms >= 7200000:
        return 'rollback', 'Two-hour trial ended without sufficient positive evidence'
    if trial['closed'] == 0 and elapsed_ms >= 1800000:
        return 'rollback', 'No completed trades in thirty minutes; effectiveness is unverified'
    return 'evaluating', 'Collecting forward paper results; improvement is not yet established'


AUDIT_SQL = '''WITH ordered AS (
 SELECT *,lag(kind) OVER w AS previous_kind,lag(side) OVER w AS previous_side,
 lag(qty) OVER w AS previous_qty,lag(entry_agent) OVER w AS previous_agent,
 lag(policy_version) OVER w AS previous_version,lag(price) OVER w AS previous_price,
 lag(fee) OVER w AS previous_fee FROM fills WINDOW w AS (ORDER BY id))
 SELECT count(*) FILTER(WHERE kind='open') AS entries,count(*) FILTER(WHERE kind='close') AS closed,
 count(*) FILTER(WHERE kind='close' AND net>0) AS wins,
 coalesce(sum(net) FILTER(WHERE kind='close'),0) AS net,coalesce(sum(fee),0) AS fees,
 coalesce(sum(previous_side*(price-previous_price)*qty) FILTER(WHERE kind='close'),0) AS gross,
 coalesce(sum(fee+previous_fee) FILTER(WHERE kind='close'),0) AS closed_fees,
 count(*) FILTER(WHERE (kind='open' AND previous_kind='open') OR
 (kind='close' AND (previous_kind IS DISTINCT FROM 'open' OR side IS DISTINCT FROM -previous_side
 OR abs(qty-previous_qty)>1e-10 OR entry_agent IS DISTINCT FROM previous_agent
 OR policy_version IS DISTINCT FROM previous_version))) AS pairing_errors FROM ordered'''


def accounting_audit(totals, account, initial_balance=None):
    errors = []
    if totals['pairing_errors']:
        errors.append('Fill pairing or policy attribution mismatch')
    for key, other in (('entries', 'entries'), ('closed', 'exits'), ('net', 'realized_net'), ('fees', 'fees')):
        if abs(totals[key]-account[other]) > 1e-7:
            errors.append('Account reconciliation mismatch: '+key)
    if totals['entries']-totals['closed'] != int(bool(account['side'])):
        errors.append('Open position count mismatch')
    if initial_balance is not None:
        expected=initial_balance+totals['gross']-totals['fees']-account['funding']
        if abs(expected-account['balance'])>1e-7:
            errors.append('Cash balance does not reconcile with gross P&L, fees, and funding')
    return dict(ok=not errors, errors=errors, **totals)


def load_evidence(cur):
    cur.execute('SELECT * FROM account WHERE id=1')
    account = dict(cur.fetchone())
    cur.execute('SELECT payload FROM runtime WHERE id=1')
    runtime = cur.fetchone()['payload']
    cur.execute('SELECT symbol,source,initial_balance FROM identity WHERE id=1')
    identity = dict(cur.fetchone())
    cur.execute(AUDIT_SQL)
    audit = accounting_audit(dict(cur.fetchone()), account, identity['initial_balance'])
    cur.execute('SELECT * FROM (SELECT * FROM fills ORDER BY id DESC LIMIT 1001) recent ORDER BY id')
    fills = cur.fetchall()
    trades, errors = paired_trades(fills)
    if errors:
        audit['ok'] = False
        audit['errors'].append('Recent trade pairing mismatch')
    recent = trades[-40:]
    evidence = dict(audit=audit, recent=summarize(recent),
                    loss_diagnostics=loss_diagnostics(recent),
                    agents={agent: summarize([t for t in recent if t['agent']==agent]) for agent in ('deterministic', 'ai')},
                    skills={skill: summarize([t for t in recent if t['skill']==skill]) for skill in ('pulse', 'recoil', 'explore', 'ai')},
                    source=identity, market={key: runtime.get(key) for key in ('spread_bps','pulse','recoil','pressure','funding_hourly')},
                    risk={key: runtime.get(key) for key in ('order_usd','leverage','stop_bps','take_bps','max_drawdown','daily_loss')},
                    account_halted=account['halted'], market_time_ms=account['market_time_ms'],
                    account_side=account['side'], last_fill_id=fills[-1]['id'] if fills else 0)
    return evidence, runtime, trades
