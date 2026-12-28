'use strict';
const $=id=>document.getElementById(id), esc=v=>String(v??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const money=v=>Number(v||0).toLocaleString('en-US',{style:'currency',currency:'USD',minimumFractionDigits:2,maximumFractionDigits:2});
const num=(v,d=0)=>Number(v||0).toLocaleString('en-US',{maximumFractionDigits:d}), cls=v=>v>0?'positive':v<0?'negative':'';
const time=t=>t?new Date(t).toLocaleTimeString('en-US',{hour12:false,timeZone:'America/New_York'}):'—';
let tab='crypto',state,lotteryModule,researchModule;
const tabs=[...document.querySelectorAll('[role=tab]')];
// Load the game models only on first use so trading views remain independent.
async function showLottery(visible){
  if(!visible&&!lotteryModule)return;
  try{
    lotteryModule??=import('./lottery.js');
    const lottery=await lotteryModule;
    lottery.setVisible(tab==='lottery');
    $('lottery-loading').hidden=true;
  }catch(error){
    $('lottery-loading').textContent='Unable to load the lottery models. Reload the dashboard to try again.';
    $('lottery-loading').hidden=false;
    console.error(error);
  }
}
function setTab(value){
  tab=value;
  for(const b of tabs){
    const selected=b.dataset.tab===tab;
    b.setAttribute('aria-selected',selected);
    b.tabIndex=selected?0:-1;
  }
  const lottery=tab==='lottery',research=tab==='research';
  for(const area of ['intro','status','footer']){
    $(`trading-${area}`).hidden=lottery;
    $(`lottery-${area}`).hidden=!lottery;
  }
  $('trading-intro').hidden=lottery||research;
  $('market-panel').hidden=lottery||research;
  $('research-panel').hidden=!research;
  $('lottery-panel').hidden=!lottery;
  $('brand-note').textContent=lottery?'DRAW GAMES':'TRADING DESK';
  document.title=lottery?'NOVA · California Lottery':research?'NOVA · Research benchmark':'NOVA · Trading desk';
  if(location.hash!=='#'+tab)history.replaceState(null,'','#'+tab);
  $('feed-label').textContent=lottery?'PACIFIC TIME':research?'FORWARD PAPER TEST':'FREE MARKET DATA';
  if(!lottery&&!research)$('market-panel').setAttribute('aria-labelledby',`${tab}-tab`);
  if(research||researchModule){
    researchModule??=import('./research.js');
    researchModule.then(module=>module.setVisible(tab==='research')).catch(()=>{
      $('research-message').textContent='Unable to load the comparison. Reload this page to try again.';
      $('research-message').hidden=false;
    });
  }
  showLottery(lottery);
  if(state)render(state);
}
tabs.forEach((b,i)=>{
  b.addEventListener('click',()=>setTab(b.dataset.tab));
  b.addEventListener('keydown',e=>{
    const next={Home:0,End:tabs.length-1,ArrowLeft:(i+tabs.length-1)%tabs.length,ArrowRight:(i+1)%tabs.length}[e.key];
    if(!Number.isInteger(next))return;
    e.preventDefault();
    setTab(tabs[next].dataset.tab);
    tabs[next].focus();
  });
});
function openFragment(){
  const target=tabs.find(t=>'#'+t.dataset.tab===location.hash);
  if(target)setTab(target.dataset.tab);
}
window.addEventListener('hashchange',openFragment);
const relevant=g=>tab==='crypto'?g<3:g>=3;
const kv=(k,v)=>`<div class="kv"><dt>${esc(k)}</dt><dd>${esc(v)}</dd></div>`;
function outcomeBreakdown(a){
  const closed=Number(a.closed||0),wins=Number(a.wins||0),nonWins=closed-wins;
  const gains=Number(a.win_sum||0),losses=Number(a.loss_sum||0);
  return `<div class="agent-stats outcome-stats"><div><span>Wins / losses or flat</span><strong>${num(wins)} / ${num(nonWins)}</strong></div><div><span>Average win</span><strong class="${cls(gains)}">${wins?money(gains/wins):'—'}</strong></div><div><span>Average loss / flat</span><strong class="${cls(-losses)}">${nonWins?money(losses/nonWins):'—'}</strong></div></div>`;
}
function winRate(stats){
  return stats?.closed ? num(100*stats.wins/stats.closed,1)+'%' : '—';
}
function resultRow(label,stats,kind){
  const count=stats.closed ? num(stats.wins)+' / '+num(stats.closed) : '0 closed';
  return `<tr class="${kind}"><th scope="row">${label}</th><td>${count}</td><td>${winRate(stats)}</td><td class="${cls(stats.net)}">${stats.closed?money(stats.net):'—'}</td></tr>`;
}
function ruleResults(a){
  const current=a.entry_rule_performance, earlier=a.earlier_entry_rule_performance;
  const complete=current?.history_complete && earlier?.history_complete;
  const rows=complete ? resultRow('Current',current,'current-rule')+resultRow('Earlier',earlier,'earlier-rule') : '';
  const missing=current?.unmatched_closes;
  const note=!complete ? 'Entry rule history unavailable. Showing lifetime results only.'
    : missing ? `${num(missing)} closed trade${missing===1?'':'s'} with an unknown entry rule included only in lifetime results.` : '';
  return `<div class="rule-label">${complete?'Current rule · '+esc(current.entry_rule):'Entry rules'}</div>
    <table class="results"><thead><tr><th scope="col">Rule</th><th scope="col">Wins / closed</th><th scope="col">Win rate</th><th scope="col">Net realized</th></tr></thead>
    <tbody>${rows}${resultRow('Lifetime',a,'lifetime')}</tbody></table>
    ${note?`<div class="rule-note">${note}</div>`:''}`;
}
function agentCard(a,version,expanded){
  const id=`${a.group}-${a.agent}`, strategy=a.current_strategy;
  const strategySummary=`Strategy v${num(version)} · ${num(strategy?.closed)} closed · ${strategy?.closed?winRate(strategy)+' wins':'no closed results'} · ${money(strategy?.net)} net`;
  return `<article class="agent">
    <div class="agent-title">${esc(a.name)}<span class="tag">${a.agent?'AI':'C17'}</span></div>
    ${ruleResults(a)}
    ${a.closed?`<div class="payoff-summary">Lifetime · <span class="positive">${money(a.win_sum)} won</span> · <span class="negative">${money(a.loss_sum)} lost</span></div>`:''}
    <div class="reason">Score ${num(a.signal,3)} · ${esc(a.reason)}</div>
    <div class="signal"><i data-strength="${Math.min(100,Math.abs(a.signal)*100)}"></i></div>
    <details data-agent="${id}" ${expanded.has(id)?'open':''}>
      <summary>Lifetime results, costs &amp; decision skips</summary>
      ${outcomeBreakdown(a)}
      <div class="reason">${strategySummary}</div>
      <dl>${kv('Lifetime entries / closed',num(a.entries)+' / '+num(a.closed))}
      ${kv('Lifetime fees',money(a.fees))}${kv('Estimated funding',money(a.funding))}
      ${kv('Average lifetime closed trade',money(a.mean_trade_net))}
      ${kv('Skip counts','Since strategy v'+version)}
      ${Object.entries(a.skips).filter(([,v])=>v).sort((a,b)=>b[1]-a[1]).map(([k,v])=>kv(k,num(v))).join('')}</dl>
    </details>
  </article>`;
}
function cryptoHistory(g){
  const seconds=Math.floor(g.trend_observed_s||0);
  if(seconds<900)return `Trend warmup · ${Math.floor(seconds/60)}m ${seconds%60}s of 15m`;
  const p=g.crypto_path;
  const setup=p?.long_setup&&p.long_setup!=='Wait'?`Long · ${esc(p.long_setup)}`
    :p?.short_setup&&p.short_setup!=='Wait'?`Short · ${esc(p.short_setup)}`:'Wait';
  return `15m move ${num(g.trend_bps,1)} bps · 60s range ${num(g.observed_range_bps,1)} bps · cost ${num(g.entry_cost_bps,1)} bps<br>Setup before score · ${setup}`;
}
function marketFeatures(g){
  const split=Array.isArray(g.deterministic_features);
  const cells=(g.features||[]).map((f,i)=>{
    const values=split
      ? `<strong>C17 ${num(g.deterministic_features[i],3)}</strong><span>AI ${num(f.value,3)}</span>`
      : `<strong>${num(f.value,3)}</strong>`;
    return `<div><span>${esc(f.name)}</span>${values}</div>`;
  });
  const crypto=g.crypto_path;
  if(crypto){
    const metric=(label,value)=>`<div><span>${label}</span><strong>${crypto.ready?num(value,2):'—'}</strong></div>`;
    cells.push(metric('Prior 14m (bps)',crypto.prior_14m_bps),metric('Prior 4m (bps)',crypto.prior_4m_bps),
      metric('60s move (bps)',crypto.move_60s_bps),metric('15s move (bps)',crypto.move_15s_bps),
      metric('60s efficiency',crypto.efficiency_60s),metric('60s range position',crypto.location_60s),
      metric('Prior low',crypto.prior_low),metric('Prior high',crypto.prior_high),metric('15s ago',crypto.mid_15s_ago));
  }
  const path=g.spy_path;
  if(path){
    const metric=(label,value)=>`<div><span>${label}</span><strong>${path.ready?num(value,2):'—'}</strong></div>`;
    cells.push(metric('20s signed R²',path.signed_r2_20s),metric('5s move / noise',path.momentum_noise_5s),
      metric('20s range position',path.range_location_20s));
  }
  const q=g.qqq_path;
  if(q){
    const metric=(label,value)=>`<div><span>${label}</span><strong>${q.ready?value:'—'}</strong></div>`;
    for(const seconds of [20,60,180])cells.push(metric(`${seconds}s move (bps)`,num(q[`move_${seconds}s_bps`],2)));
    const fresh=(g.option_candidates||[]).filter(c=>c.fresh&&c.round_trip_cost_bps!=null);
    const covered=fresh.filter(c=>c.premium_range_bps>=2*c.round_trip_cost_bps);
    cells.push(metric('5s acceleration (bps)',num(q.acceleration_bps,2)),
      metric('Failed breakout',q.failed_up&&q.failed_down?'Both':q.failed_up?'Up':q.failed_down?'Down':'None'),
      metric('Range ≥ 2× cost',`${covered.length} / ${fresh.length}`));
  }
  return `<div class="feature-grid">${cells.join('')}</div>`;
}
function render(s){
  const expanded=new Set([...document.querySelectorAll('details[open][data-agent]')].map(el=>el.dataset.agent));
  const now=s.served_ms, age=now-s.now_ms, groups=s.groups.filter((g,i)=>relevant(i));
  const stats=s.groups.flatMap(g=>g.performance),closed=stats.reduce((a,v)=>a+v.closed,0),entries=stats.reduce((a,v)=>a+v.entries,0),fees=stats.reduce((a,v)=>a+v.fees,0);
  $('connection').textContent=age>3000?'Engine snapshot stale':s.healthy?'Streams active':'Check stream status';
  $('connection').className=s.healthy?'positive':'';
  if(tab==='lottery'||tab==='research')return;
  $('time').textContent=`${time(now)} ET`;
  const paused=s.ai_retry_ms>now;
  const aiStatus=paused?`${s.ai_status}. Next retry at ${time(s.ai_retry_ms)} ET. Deterministic agents operate independently.`:s.ai_status;
  $('ai-notice').hidden=!paused;
  $('ai-notice').textContent=paused?aiStatus:'';
  const open=s.options_session_open;
  $('session').textContent=!s.calendar_fresh?'Options session clock unavailable':open?`Options session · closes ${time(s.market_close_ms)} ET`:'Options session closed · crypto runs 24/7';
  $('notice').className='notice'+(s.halted||!s.storage_ok?' error':'');
  $('notice').textContent=s.halted?(s.daily_risk_enabled?`Daily ${num(s.drawdown_limit_pct)}% paper drawdown stop reached. Entries renew after 00:00 UTC once flat; positions remain managed.`:'Portfolio drawdown stop is latched. New entries are blocked; positions remain managed.'):!s.storage_ok?'Persistence unavailable. New entries are blocked.':s.risk_renewal_pending?'Daily risk renewal is waiting for all positions to close; new entries are paused.':!s.credentials_configured?'Alpaca credentials are missing for SPY/QQQ. Kraken perpetual futures operate independently.':tab==='options'?'FREE INDICATIVE OPTIONS · Quotes are modified; trades are delayed. This simulation cannot establish executable OPRA returns.':'LOCAL PAPER TRADING · Live Kraken perpetual futures data; long/short simulated fills with fees, spread, slippage and estimated funding. No broker orders are submitted.';
  const metrics=[['Portfolio equity',money(s.equity),'Shared across crypto and options',''],['Net P&L',money(s.net),'Realized + liquidation mark; after trading costs',cls(s.net)],['Entries / closed',`${num(entries)} / ${num(closed)}`,'Across all agents and markets',''],['Max risk-window drawdown',`${num(s.max_drawdown_pct,2)}%`,`${num(s.drawdown_limit_pct,1)}% ${s.daily_risk_enabled?'daily paper':'portfolio'} stop`,s.halted?'negative':''],['Trading costs',money(fees),'Charged fees · AI and hosting excluded','']];
  $('metrics').innerHTML=metrics.map(([label,value,note,c])=>`<article class="metric"><div class="metric-label">${label}</div><div class="metric-value ${c}">${value}</div><div class="metric-note">${note}</div></article>`).join('');
  $('market-title').textContent=tab==='crypto'?'Crypto specialists':'SPY & QQQ option specialists';
  $('market-description').textContent=tab==='crypto'?'Long/short Kraken perpetual futures · independent BTC, ETH and SOL policies':'SPY anchor/reclaim · QQQ expansion/pullback · long calls and puts';
  const feed=tab==='crypto'?0:!s.streams[1]?.connected?1:2;
  $('market-status').textContent=s.streams[feed]?.status||'Waiting';
  $('markets').className=`markets ${tab}`;
  $('markets').innerHTML=groups.map(g=>{const m=g.market_snapshot,fresh=m.fresh&&now-m.recv_ms<=5000,spread=m.mid?(m.ask-m.bid)/m.mid*10000:0;
    const contracts=s.assets.filter(a=>a.group===m.group&&a.kind===2&&a.eligible);
    const recent=contracts.filter(c=>c.fresh&&now-c.recv_ms<=5000);
    let label=fresh?'● STREAMING':!m.samples?'○ WAITING':s.streams[0]?.connected?'● STALE':'● STALE / DISCONNECTED';
    if(tab==='options'){
      const ready=recent.some(c=>c.direction>0)&&recent.some(c=>c.direction<0);
      label=!s.calendar_fresh?'○ CLOCK UNAVAILABLE':!open?'○ CLOSED':
        !s.streams[1]?.connected||!s.streams[2]?.connected?'● STALE / DISCONNECTED':
        !fresh?(m.samples?'● STOCK STALE':'○ WAITING'):!ready?'● OPTIONS STALE':'● STREAMING';
    }
    return `<article class="market"><div class="market-top"><span class="symbol">${esc(g.asset)}</span><span class="${label==='● STREAMING'?'fresh':'stale'}">${label}</span></div><div class="price">${m.mid?money(m.mid):'—'}</div><div class="spread">${tab==='crypto'?'Kraken perpetual':'IEX underlying'} · ${num(spread,2)} bps spread · ${m.recv_ms?num(Math.max(0,(now-m.recv_ms)/1000),1)+'s since quote':'no quotes yet'}</div>${marketFeatures(g)}<div class="contract-note">${tab==='crypto'?`${num(m.samples)} valid quotes · ${money(s.crypto_size)} maximum position<br>${cryptoHistory(g)}`:`${contracts.length} selected contracts · ${recent.length} fresh quotes · ${money(s.option_size)} premium cap`}</div></article>`;}).join('');
  $('agents').className=`agents ${tab}`;
  $('agents').innerHTML=groups.map(g=>`<div class="agent-group"><h3>${esc(g.asset)}</h3>
    ${g.performance.map(a=>agentCard(a,s.strategy_version,expanded)).join('')}</div>`).join('');
  document.querySelectorAll('[data-strength]').forEach(el=>el.style.width=`${el.dataset.strength}%`);
  const positions=s.positions.filter(p=>relevant(p.group));$('position-count').textContent=`${positions.length} ACTIVE`;
  $('positions').innerHTML=positions.length?positions.map(p=>`<div class="position"><div class="row"><strong>${esc(p.symbol)}</strong><span class="${cls(p.unrealized)}">${money(p.unrealized)}</span></div><p>${p.agent?'AI':'Deterministic'} · ${num(p.qty,8)} ${p.group<3?'units':'contracts'} @ ${money(p.entry)} · ${p.pending===1?'Entry pending':p.pending===-1?'Exit pending':(p.side<0?'Open short':'Open long')}</p></div>`).join(''):'<div class="empty">No positions in this market. Entry and skip reasons appear above.</div>';
  $('telemetry').innerHTML=`<dl>${kv('Average C decision',num(s.mean_decision_ns,0)+' ns')}${kv('p99 decision bucket upper bound',num(s.p99_decision_upper_ns)+' ns')}${kv('Maximum observed decision',num(s.max_decision_ns)+' ns')}${kv('Mean simulated intent-to-fill',num(s.mean_fill_delay_ms,1)+' ms')}${kv('Processed quotes / rejected input',`${num(s.ticks)} / ${num(s.invalid)}`)}${kv('Persistent state',s.storage_ok?'Connected':'FAILED')}${kv('Strategy version',s.strategy_version)}${kv('Current risk peak',money(s.risk_peak))}${kv('Risk renewal',s.risk_reset_schedule||'Operator resume')}${s.risk_next_reset_ms?kv('Next renewal (UTC)',new Date(s.risk_next_reset_ms).toISOString()):''}${kv('Drawdown from current risk peak',num(s.current_drawdown_pct,2)+'%')}${kv('Recorded market samples',num(s.captured_samples))}${kv('Kraken futures fee per side',num(s.crypto_fee_bps)+' bps')}${kv('Estimated funding cost',money(s.estimated_funding)+' · '+num(s.funding_bps_hour)+' bp/hour')}${kv('Option fee per contract / side',money(s.option_fee_per_contract))}</dl><p class="metric-note">Decision timing excludes parsing, TLS, network, AI calls and exchange latency.</p>`;
  const events=s.events.filter(v=>v.symbol==='PORTFOLIO'||relevant(v.group));$('event-count').textContent=`${events.length} VISIBLE`;
  $('events').innerHTML=events.length?events.map(v=>`<tr><td>${time(v.at_ms)}</td><td>${esc(v.symbol)}</td><td>${v.symbol==='PORTFOLIO'?(v.kind==='risk_daily_reset'?'System':'Operator'):v.agent?'AI':'Deterministic'}</td><td><span class="event-badge">${esc(v.kind.replaceAll('_',' ')+(v.side&&['entry','exit','entry_intent','exit_intent'].includes(v.kind)?v.side<0?' · short':' · long':''))}</span></td><td>${v.price?money(v.price):'—'} / ${num(v.qty,6)}</td><td class="${cls(v.net)}">${v.kind==='exit'?money(v.net):'—'}</td><td>${esc(v.reason)}${!v.agent&&v.decision?.rationale&&['entry','entry_intent'].includes(v.kind)?' · '+esc(v.decision.rationale):''}${v.decision?.strategy_version?` · v${num(v.decision.strategy_version)}${v.kind==='exit'?` · ${num(v.held_ms/1000)}s held`:''}`:''}</td></tr>`).join(''):'<tr><td colspan="7" class="empty">No execution events yet. Waiting for qualifying market activity.</td></tr>';
  $('ai-status').textContent=`${aiStatus} · ${num(s.ai_calls)} calls / ${num(s.ai_errors)} errors / ${num(s.ai_tokens)} tokens this process`;
  $('policies').innerHTML=groups.map(g=>{const p=g.ai_policy;return `<article class="policy"><strong>${esc(g.asset)} · ${p.revision?'Revision '+num(p.revision):'Awaiting first review'}</strong><p>${p.model?esc(p.model):'Model router: routine review / loss diagnosis'}</p><p>${p.revision?`${(g.features||[]).map((f,i)=>esc(f.name)+' '+num(p.weights[i],2)).join(' · ')} · threshold ${num(p.threshold,2)}`:'Deterministic policies operate independently of AI availability.'}</p><p>${esc(p.rationale)}</p><p>Minimum hold ${num(p.min_hold_s)}s · reversal confirmation ${num(p.reversal_s)}s · target ${num(p.target_cost_multiple,1)}× estimated costs. Open positions retain their entry policy.</p><small>${p.expires_ms?`Policy ${p.expires_ms>now?'valid until':'expired at'} ${time(p.expires_ms)} ET`:'No approved AI policy'}</small></article>`;}).join('');
}
async function poll(){try{const r=await fetch('/api/state',{cache:'no-store',signal:AbortSignal.timeout(5000)});if(!r.ok)throw Error(`HTTP ${r.status}`);state=await r.json();render(state);}catch(e){$('connection').textContent='Connection lost';$('connection').className='negative';$('notice').textContent='Dashboard data is stale. Reconnecting to the engine…';$('notice').className='notice error';}finally{setTimeout(poll,1500);}}
openFragment();
poll();
