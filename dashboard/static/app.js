'use strict';
const $ = id => document.getElementById(id);
const finite = value => typeof value === 'number' && Number.isFinite(value);
const n = (value, digits=2) => finite(value) ? value.toLocaleString('en-US', {minimumFractionDigits:digits, maximumFractionDigits:digits}) : '—';
const money = (value, digits=2) => finite(value) ? `${value<0?'−':''}$${n(Math.abs(value),digits)}` : '—';
const signed = (value, digits=4) => finite(value) ? `${value>0?'+':value<0?'−':''}$${n(Math.abs(value),digits)}` : '—';
const percent = (value, digits=2) => finite(value) ? `${n(value,digits)}%` : '—';
const bps = value => finite(value) ? `${n(value,2)} bps` : '—';
const human = value => String(value ?? '—').replaceAll('_',' ').replace(/\b\w/g,c=>c.toUpperCase());
const utc = value => finite(value) ? new Date(value).toLocaleTimeString('en-GB',{timeZone:'UTC',hour12:false}) : '—';
const duration = ms => !finite(ms)||ms<0 ? '—' : ms<1000 ? '<1s' : ms<60000 ? `${Math.floor(ms/1000)}s` : `${Math.floor(ms/60000)}m ${Math.floor(ms%60000/1000)}s`;
const agentLabel = agent => agent==='deterministic'?'Deterministic Agent':agent==='ai'?'AI Agent':'Unattributed';
const influenceLabel = value => ({not_recorded:'AI input not recorded',none:'No AI input',aligned_advice:'AI advice aligned',reduced_size:'AI reduced size',entry_signal:'AI entry signal'})[value]||'AI input not recorded';
const latency = ns => !finite(ns) ? '—' : ns<1000 ? `${n(ns,0)} ns` : ns<1e6 ? `${n(ns/1000,2)} µs` : `${n(ns/1e6,2)} ms`;
function text(id,value){$(id).textContent=value;}
function tone(id,value){$(id).classList.remove('positive','negative','neutral');$(id).classList.add(!finite(value)||value===0?'neutral':value>0?'positive':'negative');}
function badge(id,label,kind='muted'){text(id,label);$(id).className=`badge ${kind}`;}
let snapshot=null,receivedAt=0,connected=false,range='1h',mode='equity',filter='all',agentFilter='all',visible=10,chartPoints=[];
const now = () => snapshot ? snapshot.server_ms+Date.now()-receivedAt : Date.now();

function render(data){
  snapshot=data;receivedAt=Date.now();
  const a=data.account, r=data.runtime||{}, identity=data.identity||{}, stats=data.stats||{};
  refreshStatus();
  if(!a){$('notice').hidden=false;text('notice',data.error||'Waiting for the engine to publish its first account snapshot.');return;}
  const total=a.equity-identity.initial_balance, unrealized=a.equity-a.balance;
  const symbol=identity.symbol||'PF_XBTUSD';
  text('symbol',symbol==='PF_XBTUSD'?'BTC / USD':symbol);
  text('mark',money(r.mark));text('quotes',finite(r.bid)&&finite(r.ask)?`${n(r.bid,1)} / ${n(r.ask,1)}`:'—');text('spread',finite(r.spread_bps)?`${n(r.spread_bps,2)} bps`:'—');
  text('equity',money(a.equity));text('return',finite(total)?`${total>0?'+':''}${percent(total/identity.initial_balance*100,3)}`:'—');tone('return',total);
  text('realized',signed(a.realized_net));tone('realized',a.realized_net);text('fees',money(a.fees,4));
  text('position-head',a.side===1?'Long':a.side===-1?'Short':'Flat');tone('position-head',a.side);
  text('unrealized',signed(unrealized));tone('unrealized',unrealized);
  text('closed',n(stats.closed,0));text('win-rate',stats.closed>0?percent(stats.wins/stats.closed*100,1):'—');
  badge('position-badge',a.side===1?'LONG':a.side===-1?'SHORT':'FLAT',a.side===1?'good':a.side===-1?'bad':'muted');
  text('notional',a.side?money(a.qty*r.mark):money(0));text('position-qty',a.side?`${n(a.qty,4)} ${symbol==='PF_XBTUSD'?'BTC':'units'}`:'No open position');
  text('entry-price',a.side&&r.side===a.side?money(r.entry_price):'—');text('position-mark',money(r.mark));text('position-pnl',signed(unrealized));tone('position-pnl',unrealized);
  text('entry-skill',a.side&&r.side===a.side?human(r.entry_skill):'—');
  const latestFill=data.fills?.[0];
  text('position-agent',a.side&&latestFill?.kind==='open'?agentLabel(latestFill.entry_agent):'—');
  badge('det-status',r.deterministic===true?'ENABLED':r.deterministic===false?'DISABLED':'UNKNOWN',r.deterministic?'good':'muted');
  const skills=[r.pulse_enabled&&'Pulse',r.recoil_enabled&&'Recoil',r.explore_enabled&&'Exploration'].filter(Boolean);
  text('det-skills',skills.length?skills.join(' · '):'No deterministic entry skills enabled');
  badge('ai-status',r.ai===true?'ENABLED':r.ai===false?'DISABLED':'UNKNOWN',r.ai?'good':'muted');
  text('ai-model',r.ai_model||'Awaiting engine telemetry');
  text('ai-requests',finite(r.ai_requests)?`${n(r.ai_requests,0)} / ${n(r.ai_failures,0)}`:r.ai===false?'Disabled':'—');
  text('last-decision',human(r.reason));
  for(const name of ['pulse','recoil','pressure']){
    text(`${name}-value`,finite(r[name])?`${r[name]>0?'+':''}${n(r[name],3)}`:'—');tone(`${name}-value`,r[name]);
    const value=finite(r[name])?Math.max(-1,Math.min(1,r[name])):0;
    $(`${name}-bar`).style.width=`${Math.abs(value)*50}%`;$(`${name}-bar`).style.left=`${value<0?50+value*50:50}%`;
    $(`${name}-bar`).style.background=value<0?'var(--red)':'var(--green)';
  }
  const drawdown=finite(r.peak)?Math.max(0,(r.peak-a.equity)/r.peak*100):null;
  const daily=finite(r.day_start_equity)?Math.max(0,(r.day_start_equity-a.equity)/r.day_start_equity*100):null;
  text('drawdown',`${percent(drawdown,3)} / ${percent(r.max_drawdown*100,1)}`);
  text('daily-loss',`${percent(daily,3)} / ${percent(r.daily_loss*100,1)}`);
  text('order-budget',money(r.order_usd));text('stop-take',finite(r.stop_bps)?`${n(r.stop_bps,0)} / ${n(r.take_bps,0)} bps`:'—');
  text('decision-latency',latency(r.decision_ns));text('durable-latency',finite(r.durable_ms)?`${n(r.durable_ms,3)} ms`:'—');
  badge('risk-status',a.halted?'HALTED':!finite(r.daily_loss)?'AWAITING TELEMETRY':daily!==null&&daily>=r.daily_loss*100?'DAILY LIMIT':'WITHIN LIMITS',a.halted?'bad':!finite(r.daily_loss)?'muted':daily!==null&&daily>=r.daily_loss*100?'warn':'good');
  badge('tick-count',`${n(r.ticks,0)} TICKS`);
  text('trade-summary',`${n(a.entries,0)} entries · ${n(a.exits,0)} exits`);
  renderChart();renderFills();renderDecisions();renderPerformance();renderSupervisor();renderAgentLatency();renderOpportunities();renderLossDiagnostics();
}

function refreshStatus(){
  text('clock',`${utc(now())} UTC`);
  const a=snapshot?.account,r=snapshot?.runtime||{}, serverNow=now();
  const age=a?Math.max(0,serverNow-Date.parse(a.updated_at)):Infinity;
  const quoteAge=a?Math.max(0,serverNow-a.market_time_ms):Infinity;
  const quoteFresh=quoteAge<=(r.stale_ms||3000), transportFresh=connected&&Date.now()-receivedAt<10000;
  let state='neutral',label='CONNECTING',notice='Connecting to the trading system…';
  if(snapshot){
    if(!transportFresh){state='warn';label='RECONNECTING';notice='Dashboard connection interrupted. Values show the last received snapshot.';}
    else if(!snapshot.database_ok){state='warn';label='DATABASE OFFLINE';notice=snapshot.error;}
    else if(!a){label='WAITING';notice='Waiting for the first account snapshot.';}
    else if(age>15000){state='warn';label='ENGINE STALE';notice=`No new engine state for ${duration(age)}. Displayed positions and prices may be stale.`;}
    else if(!quoteFresh){state='warn';label='QUOTES STALE';notice=`Last market quote is ${duration(quoteAge)} old. New entries require a fresh quote.`;}
    else{state='good';label='LIVE';notice='';}
  }
  $('connection').className=`status ${state}`;$('connection').replaceChildren(document.createElement('i'),document.createTextNode(label));
  $('notice').hidden=!notice;text('notice',notice||'');
  $('feed-dot').className=`dot ${quoteFresh&&transportFresh&&snapshot?.database_ok?'good':''}`;
  text('feed-status',finite(quoteAge)?`${quoteFresh?'Streaming':'Last quote'} · ${duration(quoteAge)}`:'Awaiting quotes');
  text('updated',snapshot?.last_success_ms?`Last database snapshot ${utc(snapshot.last_success_ms)} UTC`:'Waiting for first snapshot');
  text('holding-time',a?.side&&r.opened_ms?duration(Math.max(0,serverNow-r.opened_ms)):'—');
  const adviceFresh=r.ai_advice_valid&&r.ai_expires_ms>=serverNow;
  text('ai-advice',r.ai===false?'Disabled':adviceFresh?`${r.ai_side===1?'Long':r.ai_side===-1?'Short':'Hold'} · ${percent(r.ai_confidence*100,0)}`:r.ai_advice_valid?'Expired':'Awaiting advice');
  renderSupervisorStatus();
  if(a){
    const active=transportFresh&&snapshot.database_ok&&age<=15000;
    badge('execution-status',!active?'STALE / DISCONNECTED':a.halted?'RISK HALTED':quoteFresh?'PROCESSING':'AWAITING FRESH QUOTE',!active?'warn':a.halted?'bad':quoteFresh?'good':'warn');
    text('exec-market',quoteFresh?'Fresh quotes':'Quotes stale');text('exec-market-detail',`Last quote ${duration(quoteAge)} ago`);
    text('exec-engine',active?`${n(r.ticks,0)} validated ticks`:'Engine state stale');
    text('exec-engine-detail',`Last decision ${latency(r.decision_ns)}`);
    text('exec-risk',a.halted?'Risk halt':human(r.reason));text('exec-risk-detail',`${n(r.blocked,0)} blocked decisions total`);
    text('exec-fills',`${n(a.entries,0)} entries / ${n(a.exits,0)} exits`);
    text('exec-fill-detail',a.side?`${a.side>0?'Long':'Short'} position open`:'No open position');
    text('exec-memory',snapshot.database_ok?'Database connected':'Database unavailable');
    text('exec-memory-detail',finite(r.durable_ms)?`Last commit ${n(r.durable_ms,3)} ms`:'Awaiting commit timing');
    const fill=snapshot.fills?.[0];
    text('exec-latest',fill?`${utc(fill.time_ms)} UTC · ${fill.kind==='open'?'Entry':'Exit'} · ${agentLabel(fill.decision_agent)}${fill.kind==='close'?' (exit rules)':''} · ${human(fill.reason)}`:'No fills recorded');
  }
}

function timingValue(ms){
  if(!finite(ms))return '—';
  return ms>=1000?`${n(ms/1000,2)} s`:latency(ms*1e6);
}
function latencyMetric(key,label,stats,description,empty='Awaiting first sample'){
  const metric=document.createElement('div');metric.className='latency-metric';metric.dataset.metric=key;
  const title=document.createElement('h5');title.textContent=label;
  const value=document.createElement('strong');value.className='latency-value';value.textContent=stats?.count?timingValue(stats.last_ms):'—';
  const summary=document.createElement('span');summary.className='latency-summary';
  summary.textContent=stats?.count?`Avg ${timingValue(stats.mean_ms)} · p95 ${timingValue(stats.p95_ms)}`:empty;
  const detail=document.createElement('small');detail.textContent=stats?.count?`${n(stats.count,0)} samples · window ${n(stats.window_count,0)} · last ${utc(stats.observed_ms)} UTC`:description;
  if(stats?.observed_ms)detail.title=new Date(stats.observed_ms).toISOString();
  metric.title=description;metric.append(title,value,summary,detail);return metric;
}
function renderAgentLatency(){
  const r=snapshot.runtime||{},timings=r.agent_latency||{},s=snapshot.supervisor||{},review=s.state?.latency||{};
  const container=$('agent-latency');container.replaceChildren();
  const agents=[
    {key:'deterministic',name:'Deterministic Agent',data:timings.deterministic||{},scope:'Entry rules + shared risk/exit controller',
      decision:'Local rules and risk evaluation; excludes simulated fill work.',execution:'Local sizing and paper fills for deterministic entries and all exits.',trading:'Quote receipt through database commit for deterministic entries and all exits.'},
    {key:'ai',name:'Trading AI Agent',data:timings.ai||{},scope:'Model decisions + AI-owned entries',
      decision:'API request through validated advice, including failed attempts.',execution:'Local sizing and paper fills for AI-owned entries, performed by the shared engine.',trading:'Execution quote receipt through committed AI-owned entry; AI input age is reported separately.'},
    {key:'reviewer',name:'Reviewer AI Agent',data:review,scope:'Performance audit + policy review',
      decision:'API request through validated review, including failed attempts.',execution:'Full audit/evaluation cycle through its durable commit; excludes latency telemetry write.'}
  ];
  for(const agent of agents){
    const card=document.createElement('article');card.className=`latency-card ${agent.key}`;card.dataset.agent=agent.key;
    const heading=document.createElement('h4');heading.textContent=agent.name;
    const scope=document.createElement('p');scope.className='latency-scope';scope.textContent=agent.scope;
    card.append(heading,scope,latencyMetric('decision','Decision latency',agent.data.decision,agent.decision,agent.key==='deterministic'?'Awaiting engine tick':agent.key==='ai'&&r.ai===false?'AI disabled':'Awaiting timed AI request'),
      latencyMetric('execution','Execution latency',agent.data.execution,agent.execution,agent.key==='reviewer'?'Awaiting audit cycle':'No timed fills yet'));
    if(agent.key==='reviewer'){
      const metric=latencyMetric('trading','Trading latency',null,'This agent reviews performance and policies.','N/A · reviewer does not trade');
      metric.querySelector('.latency-value').textContent='N/A';card.append(metric);
      const extra=document.createElement('p');extra.className='latency-extra';
      extra.textContent=finite(s.requested_policy?.application_latency_ms)?`Policy v${s.requested_policy.id} request → applied: ${timingValue(s.requested_policy.application_latency_ms)} (includes waiting until flat)`:'Policy application timing awaits an applied request.';
      card.append(extra);
    }else{
      card.append(latencyMetric('trading','Trading latency',agent.data.trading,agent.trading,'No timed fills yet'));
      const extra=document.createElement('p');extra.className='latency-extra';
      const p=agent.data.persistence;
      extra.textContent=p?.count?`Fill commit: ${timingValue(p.last_ms)} last · ${timingValue(p.p95_ms)} p95`:'Fill commit: awaiting a timed fill';card.append(extra);
      if(agent.key==='ai')card.append(latencyMetric('signal_to_fill','AI signal → durable entry',agent.data.signal_to_fill,'AI input quote receipt through committed entry; includes queue, inference, and advice waiting.','No timed AI-owned entry yet'));
    }
    const footer=document.createElement('p');footer.className='latency-footer';
    footer.textContent=agent.key==='reviewer'?`Stored timing history · ${n(review.decision?.failures||0,0)} failed review requests`:
      agent.key==='ai'?`AI worker since ${utc(timings.ai?.worker_started_ms)} UTC · ${n(r.ai_failures||0,0)} failed requests`:
      `Engine since ${utc(timings.started_ms)} UTC`;
    card.append(footer);container.append(card);
  }
}

function renderOpportunities(){
  const experiment=snapshot.schedule_experiment,audit=snapshot.opportunity_audit||{};
  const stale=experiment&&['running','draining'].includes(experiment.status)&&now()-Date.parse(experiment.updated_at)>90000;
  badge('schedule-status',stale?'EXPERIMENT STALE':experiment?human(experiment.status).toUpperCase():'WAITING',stale?'warn':experiment?.assessment?.eligible?'good':'muted');
  text('schedule-summary',experiment?`Experiment ${experiment.id} · fixed policy v${experiment.parent_policy} · 15-second interval vs event-triggered requests (minimum 5 seconds, at most 8 per minute). Main account: ${snapshot.runtime?.ai_event_driven?'event-triggered':'15-second interval'}.`:'Waiting for an isolated comparison. Main trading continues with its current policy.');
  const container=$('schedule-lanes');container.replaceChildren();
  for(const [name,label] of [['baseline','15-second baseline'],['event','Event-triggered AI']]){
    const lane=experiment?.lanes?.[name],card=document.createElement('article');card.className='schedule-lane';card.dataset.lane=name;
    const heading=document.createElement('h4');heading.textContent=label;card.append(heading);
    const metrics=[['Closed trades',lane?n(lane.closed,0):'—'],['Trading net P&L',signed(lane?.net)],
      ['Estimated AI API cost',lane?money(lane.api_usd,4):'—'],['Net after trading + API costs',lane?.cost_complete?signed(lane.all_in_net):'Awaiting complete cost records'],
      ['Trading drawdown',money(lane?.max_drawdown_usd,4)],['AI-owned entries',lane?n(lane.ai_entries,0):'—'],
      ['AI requests / failures',lane?`${n(lane.requests,0)} / ${n(lane.failures,0)}`:'—'],['Mean response time',timingValue(lane?.api_usage?.mean_response_ms)],
      ['Mean advice age',timingValue(lane?.signal_observations?.mean_advice_age_ms)],
      ['Expired / unavailable observations',lane?`${n(lane.signal_observations?.stale_observations||0,0)} / ${n(lane.signal_observations?.unavailable_observations||0,0)}`:'—']];
    const list=document.createElement('dl');list.className='performance-stats';
    for(const [label,value] of metrics){const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=label;dd.textContent=value;row.append(dt,dd);list.append(row);}card.append(list);container.append(card);
  }
  const reasons=experiment?.assessment?.reasons||[];
  text('schedule-gates',experiment?.assessment?.eligible?'Comparison passed the paper gates. A versioned production-paper trial can be considered when the reviewer is free.':experiment?`Not eligible for promotion: ${reasons.join('; ')}.`:'No validated schedule improvement yet.');
  const groups=$('opportunity-groups');groups.replaceChildren();
  for(const group of audit.groups||[]){const item=document.createElement('div');item.className='opportunity-group';
    const label=document.createElement('strong');label.textContent=human(group.gate);
    const value=document.createElement('span');value.textContent=`${n(group.observations,0)} observations · AI ${human(group.ai_state)}${finite(group.mean_advice_age_ms)?` · mean advice age ${timingValue(group.mean_advice_age_ms)}`:''}`;
    item.append(label,value);groups.append(item);}
  if(!audit.groups?.length){const empty=document.createElement('p');empty.className='empty';empty.textContent='No recorded observations in this window.';groups.append(empty);}
  const recent=$('opportunity-recent');recent.replaceChildren();
  for(const row of audit.recent||[]){const item=document.createElement('p'),p=row.payload;item.textContent=`${utc(row.time_ms)} UTC · ${human(p.gate)} · AI ${human(p.ai_state)} · age ${timingValue(p.ai_age_ms)} · policy v${row.policy_version}`;recent.append(item);}
  const requests=$('request-recent');requests.replaceChildren();
  for(const row of audit.requests||[]){const item=document.createElement('p'),p=row.payload;item.textContent=`AI request ${utc(p.started_ms)} → ${utc(row.completed_ms)} UTC · ${timingValue(p.duration_ms)} · ${human(p.trigger)} · ${p.valid?'valid response':'failed'} · ${n(p.input_tokens,0)} input / ${n(p.output_tokens,0)} output tokens · ${finite(p.estimated_api_usd)?money(p.estimated_api_usd,6):'cost unknown'}`;requests.append(item);}
}

function renderLossDiagnostics(){
  const d=snapshot.supervisor?.state?.loss_diagnostics,c=snapshot.runtime?.effective_policy?.config||{},p=snapshot.opportunity_audit?.recent?.[0]?.payload||{};
  badge('cost-gate-status',c.deterministic_cost_gate?'QUALITY FILTER ON':'QUALITY FILTER OFF',c.deterministic_cost_gate?'good':'muted');
  const target=$('loss-breakdown');target.replaceChildren();
  if(d){const m=d.deterministic;
    for(const [label,value] of [['Closed / winners',`${n(m.closed,0)} / ${n(m.wins,0)}`],['Gross before fees and funding',`${signed(m.gross)} · ${bps(m.gross_bps)}`],['Entry + exit fees',`${money(m.fees,4)} · ${bps(m.fee_bps)}`],['Funding paid (negative = received)',money(m.funding,6)],['Net after trading costs',`${signed(m.net)} · ${bps(m.net_bps)}`],['Time exits',`${n(m.time_exits,0)} / ${n(m.closed,0)}`],...Object.entries(d.skills).map(([skill,x])=>[`${human(skill)} skill`,`${n(x.closed,0)} closed · ${signed(x.net)}`])]){
      const item=document.createElement('div');item.className='opportunity-group';const title=document.createElement('strong'),detail=document.createElement('span');title.textContent=label;detail.textContent=value;item.append(title,detail);target.append(item);
    }
  }else {const empty=document.createElement('p');empty.className='empty';empty.textContent='Waiting for a reconciled cost breakdown.';target.append(empty);}
  text('cost-gate-detail',`Decision rule: cost coverage ≥ 1×, directional price confirmation > 0 bps, and book support ≥ −0.35. Exploration cannot pass.${finite(p.det_movement_bps)?` Latest raw ${human(p.det_skill)} proposal: cost coverage ${n(p.det_cost_coverage,2)}× (${bps(p.det_movement_bps)} movement / ${bps(p.det_required_bps)} hurdle); price confirmation ${bps(p.det_price_confirmation_bps)}; book support ${n(p.det_book_support,2)}. Decision: ${human(p.det_quality_reason)}.`:''} These indicators measure observed conditions, not expected profit.`);
}
function renderSupervisorStatus(){
  const s=snapshot?.supervisor,state=s?.state||{};
  const stale=!s?.updated_at||now()-Date.parse(s.updated_at)>120000;
  const status=stale?'REVIEWER OFFLINE':human(state.status).toUpperCase();
  badge('review-status',status,stale||['review_failed','rollback_pending','audit_failed','rollback_rejected'].includes(state.status)?'warn':state.status==='retained'?'good':'muted');
}
function renderSupervisor(){
  const s=snapshot.supervisor||{},state=s.state||{},active=state.active,c=snapshot.runtime?.effective_policy?.config||{};
  renderSupervisorStatus();
  text('review-summary',state.summary||'Waiting for the first performance review.');
  text('review-audit',state.audit?state.audit.ok?`Passed · ${n(state.audit.closed,0)} closed`:'FAILED · updates paused':'Awaiting audit');
  text('review-version',`v${snapshot.runtime?.policy_version||0}${s.requested_policy&&s.requested_policy.id!==snapshot.runtime?.policy_version?` · v${s.requested_policy.id} pending`:''}`);
  const baseline=active?.baseline,trial=active?state.trial:state.last_trial;
  text('review-baseline',bps(baseline?.net_bps));
  text('review-trial',trial?`${bps(trial.net_bps)} · ${signed(trial.net)}`:'No trial yet');
  text('review-sample',trial?`${n(trial.closed,0)} closed · minimum 20`:'Awaiting trial');
  text('review-memory',`${n(s.memories||0,0)} observations`);
  const k=snapshot.runtime?.effective_policy?.knowledge||{};
  text('review-settings',c.ai_profile?`AI profile: ${human(c.ai_profile)} · Minimum confidence: ${percent(c.ai_confidence_min*100,0)} · Entry movement: ${n(c.min_move_bps,1)} bps · Maximum hold: ${duration(c.max_hold_ms)} · Exploration: ${c.explore?'enabled':'disabled'} · Feature input: ${c.tool_market_features?'on':'off'} · Skill memory: ${c.tool_skill_memory?'on':'off'} · Memory weight: ${n(c.memory_weight,2)} · Pulse / recoil thresholds: ${n(k.pulse_threshold,2)} / ${n(k.recoil_threshold,2)} · Momentum / pressure weights: ${n(k.pulse_momentum_weight,2)} / ${n(k.pulse_pressure_weight,2)}`:'Awaiting effective policy');
  const history=$('review-history');history.replaceChildren();
  for(const review of s.reviews||[]){
    const row=document.createElement('div');row.className='review-item';
    const title=document.createElement('strong');title.textContent=`${new Date(review.created_at).toLocaleString('en-GB',{timeZone:'UTC'})} UTC · ${human(review.status)}${review.policy_version?` · v${review.policy_version}`:''}`;
    const summary=document.createElement('p');summary.textContent=review.summary;row.append(title,summary);
    if(review.evaluation?.summary){const result=document.createElement('p');result.textContent=review.evaluation.summary;row.append(result);}
    history.append(row);
  }
}

function renderPerformance(){
  const container=$('agent-performance');container.replaceChildren();
  for(const p of snapshot.agent_performance||[]){
    const card=document.createElement('article');card.className=`performance-card ${p.agent}`;card.dataset.agent=p.agent;
    const header=document.createElement('div');header.className='performance-head';
    const title=document.createElement('h4');title.textContent=agentLabel(p.agent);
    const sample=document.createElement('span');sample.className='badge muted';sample.textContent=p.entries?`${n(p.closed,0)} CLOSED`:'NO ENTRIES';header.append(title,sample);
    const net=document.createElement('strong');net.className=`performance-net ${p.net_pnl>0?'positive':p.net_pnl<0?'negative':'neutral'}`;net.textContent=signed(p.net_pnl);net.dataset.metric='net_pnl';
    const caption=document.createElement('p');caption.className='performance-caption';caption.textContent='Closed net P&L';
    const list=document.createElement('dl');list.className='performance-stats';
    const metrics=[['Entries',n(p.entries,0),'entries'],['Closed trades',n(p.closed,0),'closed'],['Win rate',p.win_rate===null?'—':percent(p.win_rate*100,1),'win_rate'],['Average net / trade',signed(p.avg_net_pnl),'avg_net_pnl'],['Fees paid · all fills',money(p.fees,4),'fees'],['Open unrealized P&L',signed(p.unrealized_pnl),'unrealized_pnl']];
    for(const [label,value,key] of metrics){const item=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=label;dd.textContent=value;dd.dataset.metric=key;item.append(dt,dd);list.append(item);}
    const footer=document.createElement('div');footer.className='performance-footer';
    const exits=document.createElement('span');exits.textContent=`${n(p.exits_decided,0)} exit decisions made`;exits.dataset.metric='exits_decided';
    const open=document.createElement('span');open.textContent=`${n(p.open_positions,0)} open positions`;footer.append(exits,open);
    card.append(header,net,caption,list,footer);
    if(!p.entries){const empty=document.createElement('p');empty.className='performance-empty';empty.textContent='No entries from this agent yet. No trading performance to assess.';card.append(empty);}
    container.append(card);
  }
}

function svgNode(tag,attributes={},content){
  const node=document.createElementNS('http://www.w3.org/2000/svg',tag);
  for(const [key,value] of Object.entries(attributes))node.setAttribute(key,value);
  if(content!==undefined)node.textContent=content;return node;
}
function renderChart(){
  const a=snapshot.account,initial=snapshot.identity?.initial_balance||0;
  const current=mode==='equity'?a.equity:a.equity-initial;
  text('chart-value',mode==='equity'?money(current):signed(current));
  text('chart-change',`${signed(a.equity-initial)} since start`);tone('chart-change',a.equity-initial);
  text('chart-caption',mode==='equity'?'Sampled account equity · USD':'Equity change since initial balance · USD');text('chart-legend',mode==='equity'?'Equity':'Net P&L');
  let points=[...(snapshot.history||[])];
  if(a.market_time_ms&&finite(a.equity))points.push({time_ms:a.market_time_ms,equity:a.equity});
  const cutoff=range==='all'?0:now()-(range==='15m'?900000:3600000);
  const unique=new Map();for(const p of points)if(p.time_ms>=cutoff&&finite(p.equity))unique.set(p.time_ms,p);
  points=[...unique.values()].sort((x,y)=>x.time_ms-y.time_ms);
  const svg=$('equity-chart'),width=Math.max(280,svg.clientWidth);svg.setAttribute('viewBox',`0 0 ${width} 230`);svg.replaceChildren();$('chart-tip').hidden=true;chartPoints=[];
  if(!points.length){svg.append(svgNode('text',{x:width/2,y:115,'text-anchor':'middle',fill:'#8b998e','font-size':12},'No account history in this time range'));text('chart-window','No samples in range');return;}
  const values=points.map(p=>mode==='equity'?p.equity:p.equity-initial);
  let low=Math.min(...values),high=Math.max(...values),pad=Math.max((high-low)*.25,.01);low-=pad;high+=pad;
  const left=14,right=width-82,top=16,bottom=190;
  const start=points[0].time_ms,end=points.at(-1).time_ms;
  const x=t=>points.length===1?(left+right)/2:left+(t-start)/(end-start||1)*(right-left);
  const y=v=>bottom-(v-low)/(high-low)*(bottom-top);
  const defs=svgNode('defs'),gradient=svgNode('linearGradient',{id:'chart-fill',x1:0,y1:0,x2:0,y2:1});
  gradient.append(svgNode('stop',{offset:'0%','stop-color':'#c8f778','stop-opacity':'.14'}),svgNode('stop',{offset:'100%','stop-color':'#c8f778','stop-opacity':'0'}));defs.append(gradient);svg.append(defs);
  for(let i=0;i<4;i++){
    const value=low+(high-low)*i/3,cy=y(value);
    svg.append(svgNode('line',{x1:left,x2:right,y1:cy,y2:cy,stroke:'#2a332c','stroke-dasharray':'3 5'}));
    svg.append(svgNode('text',{x:right+12,y:cy+4,fill:'#738377','font-size':9,'font-family':'monospace'},n(value,high-low<1?3:2)));
  }
  chartPoints=points.map((p,i)=>({x:x(p.time_ms),y:y(values[i]),value:values[i],time:p.time_ms}));
  const path=chartPoints.map((p,i)=>`${i?'L':'M'}${p.x.toFixed(2)},${p.y.toFixed(2)}`).join(' ');
  if(points.length>1){svg.append(svgNode('path',{d:`${path} L${right},${bottom} L${left},${bottom} Z`,fill:'url(#chart-fill)'}));svg.append(svgNode('path',{d:path,fill:'none',stroke:'#c8f778','stroke-width':2,'stroke-linejoin':'round','stroke-linecap':'round','vector-effect':'non-scaling-stroke'}));}
  const last=chartPoints.at(-1);svg.append(svgNode('circle',{cx:last.x,cy:last.y,r:3.5,fill:'#c8f778'}));
  for(const [t,anchor,cx] of [[start,'start',left],[(start+end)/2,'middle',(left+right)/2],[end,'end',right]]){
    if(start===end&&anchor!=='middle')continue;
    svg.append(svgNode('text',{x:cx,y:219,'text-anchor':anchor,fill:'#738377','font-size':10,'font-family':'monospace'},utc(t)));
  }
  svg.setAttribute('aria-label',`${mode==='equity'?'Equity':'Net P&L'} chart, ${points.length} samples, latest ${money(current,4)}`);
  text('chart-window',`${points.length} samples · ${utc(start)}–${utc(end)} UTC`);
}
$('equity-chart').addEventListener('pointermove',event=>{
  if(!chartPoints.length)return;
  const svg=$('equity-chart'),point=svg.createSVGPoint();point.x=event.clientX;point.y=event.clientY;
  const local=point.matrixTransform(svg.getScreenCTM().inverse());
  const nearest=chartPoints.reduce((a,b)=>Math.abs(a.x-local.x)<Math.abs(b.x-local.x)?a:b);
  const tip=$('chart-tip'),rect=svg.getBoundingClientRect();tip.textContent=`${utc(nearest.time)} UTC\n${money(nearest.value,4)}`;tip.hidden=false;
  tip.style.left=`${Math.max(5,Math.min(rect.width-155,event.clientX-rect.left+10))}px`;tip.style.top='25px';
});
$('equity-chart').addEventListener('pointerleave',()=>{$('chart-tip').hidden=true;});

function cell(value,className=''){const td=document.createElement('td');td.textContent=value;td.className=className;return td;}
function renderFills(){
  const fills=snapshot.fills||[],filtered=fills.filter(f=>(filter==='all'||f.kind===filter)&&(agentFilter==='all'||f.entry_agent===agentFilter)),body=$('fills-body');body.replaceChildren();text('fill-count',n(filtered.length,0));
  if(!filtered.length){const row=document.createElement('tr'),td=cell('No fills match this view.','empty');td.colSpan=12;row.append(td);body.append(row);}
  for(const f of filtered.slice(0,visible)){
    const row=document.createElement('tr'),kind=cell(''),tag=document.createElement('span');tag.className=`badge ${f.kind==='open'?'good':'muted'}`;tag.textContent=f.kind==='open'?'ENTRY':'EXIT';kind.append(tag);
    const owner=cell(agentLabel(f.entry_agent),`agent-cell ${f.entry_agent==='ai'?'ai-owner':''}`);
    if(f.kind==='open'){const detail=document.createElement('small');detail.textContent=influenceLabel(f.ai_influence);owner.append(detail);}
    const exit=cell(f.kind==='close'?agentLabel(f.exit_agent):'—','agent-cell');
    if(f.kind==='close'&&f.exit_agent==='deterministic'){const detail=document.createElement('small');detail.textContent='Deterministic exit rules';exit.append(detail);}
    row.append(cell(utc(f.time_ms),'time-cell'),kind,owner,exit,cell(f.side===1?'Buy':'Sell',f.side===1?'positive':'negative'),cell(human(f.skill)),cell(money(f.price),'num'),cell(n(f.qty,4),'num'),cell(money(f.fee,4),'num'),cell(f.kind==='close'?signed(f.net):'—',`num ${f.kind==='close'?(f.net>0?'positive':f.net<0?'negative':''):''}`),cell(human(f.reason)),cell(`v${f.policy_version||0}`));
    row.firstChild.title=new Date(f.time_ms).toISOString();body.append(row);
  }
  $('show-more').hidden=filtered.length<=visible;text('show-more',`Show ${Math.min(20,Math.max(0,filtered.length-visible))} more fills`);
}
function renderDecisions(){
  const feed=$('decision-feed');feed.replaceChildren();
  const decisions=(snapshot.decisions||[]).slice(0,5);
  if(!decisions.length){const p=document.createElement('p');p.className='empty';p.textContent='No decisions recorded yet.';feed.append(p);}
  for(const d of decisions){
    const row=document.createElement('div');row.className='decision-item';
    const dot=document.createElement('i');dot.className=`dot ${d.kind?'good':''}`;
    const time=document.createElement('time');time.textContent=utc(d.time_ms);
    const label=document.createElement('strong');label.textContent=human(d.reason);
    if(d.kind){const owner=document.createElement('small');owner.className='decision-owner';owner.textContent=agentLabel(d.decision_agent)+(d.kind===2?' · exit rules':'');label.append(owner);}
    const elapsed=document.createElement('span');elapsed.textContent=latency(d.decision_ns);
    row.append(dot,time,label,elapsed);feed.append(row);
  }
}
function selectButtons(selector,button){document.querySelectorAll(selector).forEach(b=>{b.classList.toggle('selected',b===button);b.setAttribute('aria-pressed',String(b===button));});}
document.querySelectorAll('[data-range]').forEach(button=>button.addEventListener('click',()=>{range=button.dataset.range;selectButtons('[data-range]',button);if(snapshot?.account)renderChart();}));
document.querySelectorAll('[data-mode]').forEach(button=>button.addEventListener('click',()=>{mode=button.dataset.mode;selectButtons('[data-mode]',button);if(snapshot?.account)renderChart();}));
document.querySelectorAll('[data-filter]').forEach(button=>button.addEventListener('click',()=>{filter=button.dataset.filter;visible=10;selectButtons('[data-filter]',button);if(snapshot)renderFills();}));
$('show-more').addEventListener('click',()=>{visible+=20;renderFills();});
$('agent-filter').addEventListener('change',event=>{agentFilter=event.target.value;visible=10;if(snapshot)renderFills();});
document.querySelectorAll('nav a').forEach(link=>link.addEventListener('click',()=>{document.querySelectorAll('nav a').forEach(a=>a.classList.toggle('active',a===link));}));
async function refresh(){
  $('refresh').disabled=true;
  try{const response=await fetch('/api/snapshot',{cache:'no-store',signal:AbortSignal.timeout(5000)});if(!response.ok)throw Error('Snapshot unavailable');render(await response.json());}
  catch{connected=false;refreshStatus();}
  finally{$('refresh').disabled=false;}
}
$('refresh').addEventListener('click',refresh);
const stream=new EventSource('/api/events');
stream.addEventListener('open',()=>{connected=true;refreshStatus();});
stream.addEventListener('snapshot',event=>{try{connected=true;render(JSON.parse(event.data));}catch{connected=false;refreshStatus();}});
stream.addEventListener('error',()=>{connected=false;refreshStatus();});
setInterval(refreshStatus,1000);
new ResizeObserver(()=>{if(snapshot?.account)renderChart();}).observe($('equity-chart'));
refresh();
