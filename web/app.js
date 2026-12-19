'use strict';
const $=s=>document.querySelector(s);
const money=(v,d=2)=>Number.isFinite(v)?new Intl.NumberFormat('en-US',{style:'currency',currency:'USD',minimumFractionDigits:d,maximumFractionDigits:d}).format(v):'—';
const num=(v,d=2)=>Number.isFinite(v)?v.toFixed(d):'—';
const esc=v=>String(v??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const time=t=>t?new Date(t).toISOString().slice(11,23):'—';
const set=(id,text)=>{$(id).textContent=text};
let state=null,windowSeconds=300,tab='fills',hover=-1,lastSuccess=0,refreshCount=0;
function signed(id,v,percent=false){const el=$(id);el.textContent=percent?`${v>=0?'+':''}${num(v)}%`:money(v);el.classList.toggle('positive',v>0);el.classList.toggle('negative',v<0)}
function render(s){
  state=s;const cfg=s.config||{},archived=$('#session').value!=='live';
  const fresh=s.markets?.every(m=>m.fresh && Date.now()-m.quote_ts<cfg.stale_ms);
  const source=s.mode==='demo'?'SYNTHETIC DATA':s.mode==='replay'?'CSV REPLAY':'LIVE DATA';
  set('#mode',`PAPER · ${source}${archived?' · ARCHIVE':''}`);
  const status=archived?'Archived session':s.halted?'Risk halt':s.connected&&s.exchange_online?'Feed connected':'Feed disconnected';
  set('#side-status',status);$('#side-dot').classList.toggle('live',!archived&&s.connected&&s.exchange_online);
  set('#engine-state',archived?'ARCHIVED':s.halted?'HALTED':fresh?'RUNNING':'WAITING');
  let notice=archived?`Viewing saved session ${s.session}. Status: ${s.status||'saved'}.`:
    s.mode==='demo'?'Synthetic demonstration: exaggerated price moves exercise the system. These are not market returns.':
    s.halted?'Drawdown limit reached. New entries are disabled for this session; exits remain active on fresh quotes.':
    !s.connected?'Waiting for Kraken. Existing paper positions are valued using the last available quotes.':
    !fresh?'Connected · waiting for fresh quotes in both markets. Stale markets cannot trade.':
    `Live Kraken data · ${cfg.decision_ms} ms decisions · simulated fills · ${cfg.fee_bps} bps fee per side.`;
  set('#notice',notice);$('#notice').classList.toggle('warn',s.halted||(!fresh&&!archived)||s.mode==='demo');
  set('#equity',money(s.equity));signed('#return',s.return_pct,true);signed('#pnl',s.net_pnl);set('#realized',money(s.realized_pnl));
  set('#win-rate',s.win_rate==null?'—':num(s.win_rate,1)+'%');set('#closed',s.closed_trades);set('#drawdown',num(s.max_drawdown_pct)+'%');set('#dd-limit',num(cfg.max_drawdown_pct,1)+'%');
  set('#latency',num(s.compute_mean_us,2));set('#peak-latency',num(s.compute_max_us,2)+' µs');set('#cadence',cfg.decision_ms+' ms');
  set('#queue',`${s.queue_depth??0} / ${s.queue_capacity??64}`);set('#memory',num(s.engine_bytes/1024,1)+' KiB');set('#database',s.database_ok?'Connected':'Disabled / unavailable');
  $('#market-cards').innerHTML=(s.markets||[]).map((m,i)=>`<article class="market-card">
    <div class="market-title"><div class="asset"><span class="coin ${i?'eth':''}">${i?'Ξ':'₿'}</span><div><h3>${esc(m.symbol)}</h3><small>${i?'ETHEREUM':'BITCOIN'} · SPOT</small></div></div><span class="tiny-pill">${archived?'SAVED':m.fresh?'STREAMING':'STALE'}</span></div>
    <div class="quote-price">${m.bid>0?money((m.bid+m.ask)/2):'—'}</div>
    <div class="quote-meta"><span>BID ${m.bid>0?money(m.bid):'—'}</span><span>ASK ${m.ask>0?money(m.ask):'—'}</span><span>${num(m.spread_bps,2)} bps</span></div>
    <div class="signals">
      <div class="signal"><span>Flow agreement</span><strong>${num(m.flow_alignment,3)}</strong><span>0.5s / 3s: ${num(m.flow,2)} / ${num(m.flow_slow,2)}</span><meter min="-1" max="1" value="${m.flow_alignment??0}" aria-label="Flow agreement"></meter></div>
      <div class="signal"><span>Quote response · 1s</span><strong>${num(m.quote_response,3)}</strong><meter min="-1" max="1" value="${m.quote_response??0}" aria-label="Quote response"></meter></div>
      <div class="signal"><span>Cost coverage</span><strong>${num(m.cost_coverage,2)}×</strong><meter min="0" max="2" value="${m.cost_coverage??0}" aria-label="Cost coverage"></meter></div>
      <div class="signal"><span>Microprice · 0.5s</span><strong>${num(m.micro_fast_bps,3)} <small>bps</small></strong><meter min="-1" max="1" value="${m.micro_signal??0}" aria-label="Fresh microprice pressure"></meter></div>
      <div class="signal"><span>Microprice · 3s</span><strong>${num(m.micro_slow_bps,3)} <small>bps</small></strong><meter min="-1" max="1" value="${m.micro_signal??0}" aria-label="Persistent microprice pressure"></meter></div>
      <div class="signal"><span>Drift agreement</span><strong>${num(m.drift_agreement,3)}</strong><meter min="-1" max="1" value="${m.drift_agreement??0}" aria-label="Drift agreement"></meter></div>
    </div>
    <div class="gate"><span>${esc(m.gate)}</span><strong>${num(m.edge_bps,1)} bps net proxy</strong></div>
    <p class="inventory">${m.qty>0?`${num(m.qty,8)} ${esc(m.symbol.split('/')[0])} · ENTRY ${money(m.entry)} · UNREALIZED ${money(m.unrealized_pnl)}`:'FLAT · NO OPEN POSITION'}</p>
    <p class="inventory">TRADE AGE ${m.trade_age_ms==null?'—':num(m.trade_age_ms/1000,1)+'s'} · COST ${num(m.cost_bps,1)} bps · QUOTE QUALITY ${num((m.freshness??0)*100,0)}%</p>
    ${m.opportunity?`<div class="research-block"><div class="research-title"><strong>Movement research</strong><span>${m.opportunity.candidates} candidates · no orders</span></div>
      <div class="research-grid"><div><span>30s move / threshold</span><strong>${num(m.opportunity.momentum_30_bps,1)} / ${num(m.opportunity.momentum_threshold_bps,1)} bps</strong></div>
      <div><span>120s range / cost</span><strong>${num(m.opportunity.range_120_bps,1)} / ${num(m.opportunity.required_move_bps,1)} bps</strong></div>
      <div><span>Directional efficiency</span><strong>${num(m.opportunity.efficiency_30,2)}</strong></div><div><span>30s realized variation</span><strong>${num(m.opportunity.volatility_30_bps,1)} bps</strong></div></div>
      <p>${esc(m.opportunity.status)} · ${m.opportunity.cost_blocked} candidates below range/cost check</p>
      <p>Pattern: ${esc(m.opportunity.candidate)}. Thresholds adapt separately to ${esc(m.symbol.split('/')[0])} volatility. Past range does not predict future profit.</p></div>`:''}
  </article>`).join('');
  set('#fill-count',s.fills_count||0);set('#event-count',s.events?.length||0);
  const fills=[...(s.fills||[])].reverse();
  $('#fills-body').innerHTML=fills.map(f=>`<tr><td>${time(f.timestamp)}</td><td>${esc(f.symbol)}</td><td><span class="side-tag ${f.side==='SELL'?'sell':''}">${esc(f.side)}</span></td><td>${num(f.qty,8)}</td><td>${money(f.price)}</td><td>${money(f.fee,4)}</td><td class="${f.pnl>0?'positive':f.pnl<0?'negative':''}">${f.side==='SELL'?money(f.pnl):'—'}</td><td>${esc(f.reason)}</td></tr>`).join('');
  $('#fills-empty').hidden=!!fills.length;renderEvents();
  const params=[['Taker fee / side',num(cfg.fee_bps,1)+' bps'],['Slippage / side',num(cfg.slippage_bps,1)+' bps'],['Position cap',money(cfg.max_position_usd,0)],['Trade risk budget',num(cfg.risk_pct)+'%'],['Stop / take profit',`${cfg.stop_bps} / ${cfg.take_bps} bps`],['Maximum hold',cfg.max_hold_seconds+' sec'],['Cash available',money(s.cash)],['Total fees paid',money(s.fees)],['Unrealized P&L',money(s.unrealized_pnl)],['Profit factor',s.profit_factor==null?'—':num(s.profit_factor)],['Min. fill delay',cfg.fill_latency_ms+' ms'],['Warmup',cfg.warmup_seconds+' sec']];
  $('#parameter-grid').innerHTML=params.map(([label,value])=>`<div><span>${esc(label)}</span><strong>${esc(value)}</strong></div>`).join('');
  set('#last-update',`${archived?'Saved':'Updated'} ${time(s.timestamp)} UTC`);drawChart();
}
function renderEvents(){
  const filter=$('#event-filter').value;
  const matches={feed:/feed|connect|subscription|exchange/,signal:/signal|fill|order|candidate/,risk:/risk|storage/};
  const events=[...(state?.events||[])].reverse().filter(e=>!filter||matches[filter].test(e.kind));
  $('#events-list').innerHTML=events.map(e=>`<div class="event"><time>${time(e.timestamp)}</time><span class="event-kind">${esc(e.kind)}</span><p>${esc(e.message)}</p></div>`).join('');
  $('#events-empty').hidden=!!events.length;
}
function chartPoints(){const h=state?.history||[];const end=h.at(-1)?.timestamp||0;return h.filter(p=>p.timestamp>=end-windowSeconds*1000)}
function drawChart(){
  const canvas=$('#chart'),ctx=canvas.getContext('2d'),box=canvas.getBoundingClientRect(),dpr=window.devicePixelRatio||1;
  canvas.width=Math.round(box.width*dpr);canvas.height=Math.round(box.height*dpr);ctx.scale(dpr,dpr);
  const w=box.width,h=box.height,points=chartPoints();$('#chart-empty').hidden=points.length>1;if(points.length<2)return;
  const left=8,right=w-74,top=16,bottom=h-24;
  let min=Math.min(...points.map(p=>p.equity)),max=Math.max(...points.map(p=>p.equity));
  const pad=Math.max((max-min)*.18,state.initial_capital*.0001);min-=pad;max+=pad;
  const x=p=>left+(p.timestamp-points[0].timestamp)/(points.at(-1).timestamp-points[0].timestamp)*(right-left);
  const y=v=>bottom-(v-min)/(max-min)*(bottom-top);
  ctx.font='9px monospace';ctx.fillStyle='#7c8980';ctx.strokeStyle='#272e30';ctx.lineWidth=1;
  for(let i=0;i<4;i++){const yy=top+i*(bottom-top)/3;ctx.beginPath();ctx.moveTo(left,yy);ctx.lineTo(right,yy);ctx.stroke();ctx.fillText(money(max-i*(max-min)/3),right+9,yy+3)}
  ctx.fillText(time(points[0].timestamp).slice(0,8),left,h-5);ctx.fillText(time(points.at(-1).timestamp).slice(0,8),right-50,h-5);
  const gradient=ctx.createLinearGradient(0,top,0,bottom);gradient.addColorStop(0,'rgba(204,242,121,.16)');gradient.addColorStop(1,'rgba(204,242,121,0)');
  ctx.beginPath();ctx.moveTo(x(points[0]),bottom);points.forEach(p=>ctx.lineTo(x(p),y(p.equity)));ctx.lineTo(right,bottom);ctx.closePath();ctx.fillStyle=gradient;ctx.fill();
  ctx.beginPath();points.forEach((p,i)=>i?ctx.lineTo(x(p),y(p.equity)):ctx.moveTo(x(p),y(p.equity)));ctx.strokeStyle='#ccf279';ctx.lineWidth=1.8;ctx.stroke();
  const p=points[Math.max(0,Math.min(points.length-1,hover<0?points.length-1:Math.round(hover*(points.length-1))))];
  ctx.fillStyle='#ccf279';ctx.beginPath();ctx.arc(x(p),y(p.equity),3,0,Math.PI*2);ctx.fill();
  if(hover>=0){ctx.setLineDash([3,4]);ctx.strokeStyle='#62704f';ctx.beginPath();ctx.moveTo(x(p),top);ctx.lineTo(x(p),bottom);ctx.stroke();ctx.setLineDash([])}
  set('#chart-readout',`${time(p.timestamp).slice(0,8)} · ${money(p.equity)}`);
}
async function refreshSessions(){try{const response=await fetch('/api/sessions');if(!response.ok)return;const sessions=await response.json();const select=$('#session'),selected=select.value;select.innerHTML='<option value="live">Current session</option>'+sessions.map(s=>`<option value="${s.id}">#${s.id} · ${esc(s.mode)} · ${esc(s.status)}</option>`).join('');select.value=selected}catch{}}
async function refresh(){
  try{const id=$('#session').value;const response=await fetch(id==='live'?'/api/state':`/api/session?id=${encodeURIComponent(id)}`,{signal:AbortSignal.timeout(5000)});if(!response.ok)throw new Error('HTTP '+response.status);const data=await response.json();lastSuccess=Date.now();render(data);if(refreshCount++%30===0)refreshSessions()}
  catch(error){set('#notice',`Dashboard connection unavailable. Displayed values may be stale. ${error.message}`);$('#notice').classList.add('warn');set('#side-status','Dashboard disconnected');$('#side-dot').classList.remove('live')}
  finally{setTimeout(refresh,1000)}
}
document.querySelectorAll('[data-window]').forEach(b=>b.addEventListener('click',()=>{windowSeconds=Number(b.dataset.window);document.querySelectorAll('[data-window]').forEach(x=>x.classList.toggle('selected',x===b));drawChart()}));
for(const name of ['fills','events'])$(`#${name}-tab`).addEventListener('click',()=>{tab=name;for(const n of ['fills','events']){$(`#${n}-view`).hidden=n!==tab;$(`#${n}-tab`).classList.toggle('selected',n===tab);$(`#${n}-tab`).setAttribute('aria-selected',String(n===tab))}$('#event-filter').hidden=tab!=='events';$('#export').hidden=tab!=='fills'});
$('#event-filter').addEventListener('change',renderEvents);$('#session').addEventListener('change',()=>{hover=-1;set('#notice','Loading selected session…')});
$('#chart').addEventListener('pointermove',e=>{const box=e.currentTarget.getBoundingClientRect();hover=Math.max(0,Math.min(1,(e.clientX-box.left-8)/(box.width-82)));drawChart()});
$('#chart').addEventListener('pointerleave',()=>{hover=-1;drawChart()});window.addEventListener('resize',drawChart);
$('#export').addEventListener('click',()=>{if(!state)return;const keys=['timestamp','symbol','side','qty','price','fee','pnl','reason'];const csv=[keys.join(','),...(state.fills||[]).map(f=>keys.map(k=>'"'+String(f[k]??'').replaceAll('"','""')+'"').join(','))].join('\n');const url=URL.createObjectURL(new Blob([csv],{type:'text/csv'}));const a=document.createElement('a');a.href=url;a.download=`pulse-session-${state.session}-recent-fills.csv`;a.click();setTimeout(()=>URL.revokeObjectURL(url),1000)});
setInterval(()=>{set('#clock',new Date().toISOString().slice(11,19)+' UTC');if(lastSuccess&&Date.now()-lastSuccess>6000){set('#side-status','Dashboard data stale');$('#side-dot').classList.remove('live')}},1000);
refresh();
