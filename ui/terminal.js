'use strict';
const $=id=>document.getElementById(id);
const fmt=(n,d=2)=>Number.isFinite(n)?n.toLocaleString('en-US',{minimumFractionDigits:d,maximumFractionDigits:d}):'—';
const usd=(n,d=2)=>Number.isFinite(n)?(n<0?'−$':'$')+fmt(Math.abs(n),d):'—';
const pct=(n,d=2)=>Number.isFinite(n)?fmt(n,d)+'%':'—';
const tone=v=>v>0?'profit':v<0?'loss':'';
const utc=t=>new Date(t).toISOString().slice(11,19);
const esc=s=>String(s).replace(/[&<>"']/g,c=>'&#'+c.charCodeAt(0)+';');
const metric=(name,amount,extra,cls='')=>'<div class="metric"><span>'+name+'</span><b class="'+cls+'">'+amount+'</b><span>'+extra+'</span></div>';
const pair=(key,value)=>'<div><span>'+key+'</span><b>'+value+'</b></div>';
let last,points=[],shown=[];
function plot(){
  const c=$('chart'),ctx=c.getContext('2d'),w=c.clientWidth,h=c.clientHeight,r=devicePixelRatio||1;
  c.width=w*r;c.height=h*r;ctx.scale(r,r);
  if(!points.length)return;
  const seq=points.map(x=>x.y),min=Math.min(...seq),max=Math.max(...seq),pad=Math.max(.25,(max-min)*.2);
  const first=points[0].t,span=Math.max(1000,points.at(-1).t-first);
  const x=t=>3+(w-92)*(t-first)/span,y=n=>10+(h-38)*(max+pad-n)/(max-min+2*pad);
  ctx.font='11px monospace';ctx.fillStyle='#94a5be';
  for(let k=0;k<4;k++){
    const val=min-pad+k*(max-min+2*pad)/3;
    ctx.fillText(usd(val),w-83,y(val)+4);
    ctx.strokeStyle='#253143';ctx.beginPath();ctx.moveTo(0,y(val));ctx.lineTo(w-88,y(val));ctx.stroke();
  }
  ctx.fillText(utc(first),0,h-4);
  if(w>200)ctx.fillText(utc(points.at(-1).t),w-139,h-4);
  ctx.lineWidth=2;ctx.strokeStyle='#5de1bf';ctx.beginPath();
  points.forEach(({t,y:v})=>ctx.lineTo(x(t),y(v)));ctx.stroke();
  const end=points.at(-1);
  ctx.fillStyle='#5de1bf';ctx.beginPath();ctx.arc(x(end.t),y(end.y),3,0,Math.PI*2);ctx.fill();
  $('period').textContent='Last '+Math.round(span/1000)+'s · UTC';
}
function render(s){
  points=s.curve||[];
  last=s;
  const fresh=s.online&&s.markets.every(m=>m.ready);
  $('live').textContent=s.halted?'Risk halt':fresh?'Live data':'Waiting for data';
  $('live').className=s.halted?'loss':fresh?'profit':'accent';
  $('clock').textContent='Run '+s.run+'  /  '+utc(s.now)+' UTC';
  $('error').hidden=fresh&&!s.halted;
  $('error').textContent=s.incomplete?'Incomplete funding history. Entries halted.':s.liquidating?'Maintenance breached. Unwind in progress.':s.halted?'Risk limit reached. Entries halted for this run.':'Waiting for fresh contracts, marks and depth. Last known values may be stale.';
  $('metrics').innerHTML=metric('Exit equity',usd(s.equity),pct(100*s.pnl/s.deposit)+' since start')+
    metric('Net P&L',usd(s.pnl),usd(s.realized)+' realized',tone(s.pnl))+
    metric('Total fees',usd(s.fees,3),s.fills+' simulated fills')+
    metric('Closed trades',fmt(s.closed,0),s.closed?pct(100*s.wins/s.closed,1)+' wins':'No round trips')+
    metric('Max drawdown',pct(s.drawdown_pct),pct(s.halt_pct,1)+' limit');
  $('cap').textContent=fmt(s.max_leverage,1)+'× entry cap';
  $('margin').innerHTML=[['Mark equity',usd(s.mark_equity)],['Exposure',usd(s.exposure)],['Initial / maintenance',usd(s.initial)+' / '+usd(s.maintenance)],
    ['Free margin',usd(s.free)],['Funding P&L',usd(s.funding,6)],['Liquidations',s.liquidations]].map(([k,v])=>'<div class="line"><span>'+k+'</span><b>'+v+'</b></div>').join('');
  if(points.at(-1)?.t!==s.now)points.push({t:s.now,y:s.equity});
  points=points.filter(p=>s.now-p.t<=300000);plot();
  $('speed').textContent='Local decision · mean '+fmt(s.avg_us,2)+' µs · p99 ≤ '+fmt(s.p99_bound_us,2)+' µs';
  $('contracts').innerHTML=s.markets.map(m=>{
    const pos=m.units?(m.units>0?'LONG ':'SHORT ')+fmt(Math.abs(m.units),4)+' at '+usd(m.entry)+' · Open P&L '+usd(m.unrealized):'FLAT · '+fmt(m.closed,0)+' closed';
    const funding=m.mark==null?'—':pct(m.rate*100,5);
    return '<article class="box card"><div class="line"><h3>'+esc(m.asset)+' / USD <small>PERP</small></h3><span class="tag">'+esc(m.gate)+'</span></div>'+
      '<div class="price">'+usd(m.mark)+'</div><div class="muted">Mark · Bid '+usd(m.bid)+' &nbsp;/&nbsp; Ask '+usd(m.ask)+'</div><div class="facts">'+
      pair('Trade flow',fmt(m.flow))+pair('Book bias',fmt(m.depth))+pair('15s impulse',fmt(m.impulse_bp)+' bp')+
      pair('60s range',fmt(m.range_bp)+' bp')+pair('Cost estimate',fmt(m.cost_bp)+' bp')+pair('Hourly funding',funding)+
      pair('Price tick',usd(m.tick))+pair('Size step',fmt(m.lot,4))+pair('Open interest',fmt(m.oi,2))+
      pair('60s observations',m.observed)+pair('Positive',m.positive)+pair('Recent net',m.observed?fmt(m.recent_net_bp)+' bp':'—')+
      (m.decision?pair('Entry orders / cancelled',m.decision.entries_queued+' / '+m.decision.entries_cancelled)+
      pair('Entry fills / rejected',m.decision.entry_fills+' / '+m.decision.entries_rejected)+
      pair('Baseline outcome gate',m.decision.baseline_paused?'Paused: negative returns':'Not paused'):'')+
      '</div><div class="position">'+pos+'<br>Margin '+usd(m.initial)+' · Funding '+usd(m.funding,6)+'</div></article>';
  }).join('');
  $('limits').textContent='Taker fee '+s.fee_bp+' bp per side, '+s.slip_bp+' bp slippage plus adverse tick rounding and depth impact. Orders wait at least '+s.delay_ms+' ms. Each position is capped at '+usd(s.max_trade,0)+' with a '+pct(s.risk_pct)+' risk budget. Baseline stops at 24 bp, target at 45 bp, maximum hold 180 seconds. See Strategy research for active limits. Gaps can increase losses.';
  renderManual(s);
  benchmarks(s);
  research(s);
  opportunities(s);
  signals(s);
  ledger();
}
let settingsLoaded=false,operatorToken='';
function loadSettings(c){
  if(!c)return;
  $('det-enabled').checked=c.deterministic_enabled;$('llm-enabled').checked=c.llm_enabled;
  $('agent-model').value=c.model;$('daily-calls').value=c.max_calls_per_day;
  $('input-price').value=c.input_usd_per_million;$('cached-price').value=c.cached_usd_per_million;
  $('output-price').value=c.output_usd_per_million;settingsLoaded=true;
}
function benchmarks(s){
  if(!settingsLoaded)loadSettings(s.research_control);
  const c=s.research_control||{};
  $('credential-status').textContent=c.credential_rejected?'API credential rejected':c.credential_configured?'API credential configured · revision '+c.revision:'API credential missing';
  $('benchmarks').innerHTML=(s.benchmarks||[]).map(b=>{
    const a=b.account,llm=b.engine==='llm';
    const state=!b.enabled?'Disabled':a.markets.some(m=>m.adaptive)?'Trading qualified models':'Research active';
    return '<article class="box study benchmark"><div class="line"><h3>'+(llm?'LLM research agent':'Deterministic coordinator')+'</h3><span class="tag">'+state+'</span></div>'+
      pair('Paper net P&L',usd(a.pnl))+pair('Net after API estimate',usd(b.pnl_after_api_estimate))+
      pair('Exit equity / initial balance',usd(a.equity)+' / '+usd(a.deposit))+
      pair('Closed trades / fills',a.closed+' / '+a.fills)+pair('Max drawdown',pct(a.drawdown_pct))+
      pair('Fees / funding',usd(a.fees,4)+' / '+usd(a.funding,4))+
      pair('API calls / tokens',b.api_calls+' / '+fmt(b.input_tokens+b.output_tokens,0))+
      pair('Input / cached / output tokens',fmt(b.input_tokens,0)+' / '+fmt(b.cached_tokens,0)+' / '+fmt(b.output_tokens,0))+
      pair('Estimated API cost',usd(b.estimated_api_usd,5)+(b.unpriced_calls?' + '+b.unpriced_calls+' unpriced calls':''))+
      a.markets.map(m=>pair(esc(m.asset)+' · entries / closed',m.decision.entry_fills+' / '+m.closed)+
        pair(esc(m.asset)+' · decision',esc(m.gate))+pair(esc(m.asset)+' · research',esc(m.coordinator_status))).join('')+
      '<p class="muted">'+(llm?'Bounded OpenAI tool calls; model chooses experiments.':'Reproducible selection and structured memory. Zero LLM-token usage.')+'</p></article>';
  }).join('');
}
$('reload-settings').onclick=async()=>{
  try{loadSettings(await get('/api/research/control'));$('control-result').textContent='Saved settings loaded';}
  catch{$('control-result').textContent='Unable to load settings';}
};
$('research-form').onsubmit=async event=>{
  event.preventDefault();
  const token=$('operator-token').value||operatorToken;
  const body={deterministic_enabled:$('det-enabled').checked,llm_enabled:$('llm-enabled').checked,
    model:$('agent-model').value,max_calls_per_day:Number($('daily-calls').value),
    input_usd_per_million:Number($('input-price').value),cached_usd_per_million:Number($('cached-price').value),
    output_usd_per_million:Number($('output-price').value)};
  if($('api-key').value)body.api_key=$('api-key').value;
  $('save-research').disabled=true;$('control-result').textContent='Applying…';
  try{
    const r=await fetch('/api/research/control',{method:'POST',headers:{'Content-Type':'application/json',Authorization:'Bearer '+token},body:JSON.stringify(body),signal:AbortSignal.timeout(10000)});
    if(!r.ok)throw Error(r.status===401?'Operator token rejected':'Update failed ('+r.status+')');
    loadSettings(await r.json());operatorToken=token;$('operator-token').value='';$('operator-token').required=false;
    $('control-result').textContent='Applied without restart';
  }catch(e){$('control-result').textContent=e.message;}
  finally{$('api-key').value='';$('save-research').disabled=false;}
};
let manualBusy=false,manualPreview=null,manualPending=null,manualKnown=false,manualWatch=0;
function manualToken(){return $('manual-token').value||operatorToken||$('operator-token').value;}
function rememberManualToken(token){operatorToken=token;$('manual-token').value='';$('operator-token').value='';$('operator-token').required=false;}
function renderManual(s){
  const a=s.manual;if(!a)return;
  $('manual-metrics').innerHTML=metric('Manual exit equity',usd(a.equity),usd(a.deposit)+' initial')+
    metric('Manual net P&L',usd(a.pnl),usd(a.realized)+' realized',tone(a.pnl))+
    metric('Manual fills / closed',a.fills+' / '+a.closed,usd(a.fees,4)+' fees')+
    metric('Manual drawdown',pct(a.drawdown_pct),a.halted?'Entries halted':pct(a.halt_pct)+' limit');
  if(!$('manual-cards').children.length)$('manual-cards').innerHTML=a.markets.map((m,i)=>
    '<article class="box manual-card"><div class="line"><h3>'+esc(m.asset)+' / USD</h3><span class="tag">Manual paper</span></div>'+
    '<div id="manual-state-'+i+'" class="position"></div><label>Notional USD <input id="manual-usd-'+i+'" type="number" min="0.01" step="0.01" max="'+a.max_trade+'" value="'+Math.min(100,a.max_trade)+'"></label>'+
    '<div class="controls">'+['buy','sell','close','cancel'].map(action=>'<button type="button" data-pair="'+i+'" data-action="'+action+'" id="manual-'+action+'-'+i+'">'+({buy:'Buy / Long',sell:'Sell / Short',close:'Close position',cancel:'Cancel entry'})[action]+'</button>').join('')+'</div></article>').join('');
  a.markets.forEach((m,i)=>{
    $('manual-state-'+i).textContent=(m.units?(m.units>0?'Long ':'Short ')+fmt(Math.abs(m.units),6)+' at '+usd(m.entry):'Flat')+
      ' · '+m.gate+' · '+m.closed+' closed · '+usd(m.unrealized)+' open P&L';
    const busy=manualBusy||!!manualPending;
    for(const action of ['buy','sell'])$('manual-'+action+'-'+i).disabled=busy||a.halted||!m.ready||!!m.units||!!m.order;
    const uncertain=manualBusy||!!manualPending&&!manualKnown;
    $('manual-close-'+i).disabled=uncertain||!m.units||!!m.order;
    $('manual-cancel-'+i).disabled=uncertain||!m.order||!!m.units;
  });
}
function manualMessage(message){$('manual-result').textContent=message;if(last)renderManual(last);}
async function manualFetch(path,body){
  const token=manualToken();if(!token)throw Error('Enter the operator token to trade in the manual paper account.');
  const res=await fetch(path,{method:body?'POST':'GET',headers:{Authorization:'Bearer '+token,...(body?{'Content-Type':'application/json'}:{})},body:body?JSON.stringify(body):undefined,signal:AbortSignal.timeout(5000)});
  const data=await res.json();
  if(!res.ok){const e=Error(data.error||'Manual request failed ('+res.status+')');e.status=res.status;throw e;}
  rememberManualToken(token);return data;
}
function manualId(){
  return 'manual-'+Array.from(crypto.getRandomValues(new Uint8Array(16)),n=>n.toString(16).padStart(2,'0')).join('');
}
async function followManual(result,watch){
  for(let k=0;k<12&&['received','queued'].includes(result.status);k++){
    if(watch!==manualWatch)return;
    manualMessage(result.symbol+' · '+result.status+' · '+(result.reason||'Awaiting execution checks'));
    await new Promise(resolve=>setTimeout(resolve,600));
    result=await manualFetch('/api/manual/order?run='+result.run+'&request_id='+encodeURIComponent(result.request_id));
  }
  if(watch!==manualWatch)return;
  if(!['received','queued'].includes(result.status)){
    manualPending=null;$('manual-retry').hidden=true;
    manualMessage(result.symbol+' · '+result.status+' · '+result.reason+(result.status==='exit_fill'?' · Check the remaining position for partial exits.':''));
  }else{
    $('manual-retry').hidden=false;
    manualMessage(result.symbol+' · '+result.status+' · Awaiting a fill; check the same request again.');
  }
}
async function sendManual(body){
  if(manualBusy)return;
  const watch=++manualWatch;
  manualBusy=true;manualKnown=false;manualPending=body;$('manual-retry').hidden=true;manualMessage('Submitting manual paper request…');
  try{
    const result=await manualFetch('/api/manual/order',body);
    manualKnown=true;manualBusy=false;if(last)renderManual(last);
    await followManual(result,watch);
  }catch(e){
    if(watch!==manualWatch)return;
    if(e.status&&e.status<500){manualPending=null;$('manual-retry').hidden=true;}
    else $('manual-retry').hidden=false;
    manualMessage(e.message+(manualPending?' Outcome is not confirmed. Retry the same request; do not submit a new one.':''));
  }finally{if(watch===manualWatch){manualBusy=false;if(last)renderManual(last);}}
}
$('manual-cards').onclick=async event=>{
  const button=event.target.closest('button[data-action]');if(!button||button.disabled)return;
  const i=Number(button.dataset.pair),action=button.dataset.action,m=last?.manual?.markets[i];if(!m)return;
  if(action==='close'||action==='cancel'){
    await sendManual({run:last.run,request_id:manualId(),symbol:m.symbol,action});return;
  }
  const input=$('manual-usd-'+i);if(!input.reportValidity())return;
  manualBusy=true;manualMessage('Loading a fresh paper-trade estimate…');
  try{
    const q=await manualFetch('/api/manual/quote?symbol='+encodeURIComponent(m.symbol)+'&side='+action+'&usd='+encodeURIComponent(input.value));
    manualPreview=q;$('manual-review-title').textContent='Review '+m.asset+' paper '+action;
    $('manual-review-detail').innerHTML=pair('Requested notional',usd(q.usd))+pair('Estimated units',fmt(q.estimated_units,6))+
      pair('Estimated entry',usd(q.estimated_entry))+pair('Estimated entry fee',usd(q.estimated_entry_fee,4))+
      pair('Estimated round-trip cost',usd(q.estimated_roundtrip_cost_usd,4)+' / '+bp(q.estimated_roundtrip_cost_bp))+
      pair('Stop / target / maximum hold',q.stop_bp+' bp / '+q.target_bp+' bp / '+q.max_hold_s+'s')+pair('Minimum simulated delay',q.delay_ms+' ms');
    $('manual-review').showModal();manualMessage('Review the estimate and confirm to submit a paper order.');
  }catch(e){manualMessage(e.message);}
  finally{manualBusy=false;if(last)renderManual(last);}
};
$('manual-dismiss').onclick=()=>{$('manual-review').close();manualPreview=null;};
$('manual-confirm').onclick=async()=>{
  const q=manualPreview;if(!q)return;
  manualPreview=null;$('manual-review').close();
  await sendManual({run:q.run,request_id:manualId(),symbol:q.symbol,action:q.side,usd:q.usd,quote_ms:q.quote_ms});
};
$('manual-retry').onclick=()=>{if(manualPending)sendManual(manualPending);};
function ledger(){
  const filter=$('filter').value;
  const account=$('account-filter').value;
  const events=account==='reference'?last?.events:account==='manual'?last?.manual?.events:last?.benchmarks?.find(b=>b.engine===account)?.account.events;
  shown=[...(events||[])].reverse().filter(e=>filter==='all'||(filter==='fills'?e.price>0:filter==='funding'?e.kind==='Funding':filter==='filtered'?e.kind==='Filtered':filter==='checks'?e.kind==='Forecast':e.kind==='Observation'));
  $('events').innerHTML=shown.map(e=>{
    const value=e.return_bp??e.pnl;
    const outcome=e.return_bp!=null?fmt(value)+' bp':e.kind.startsWith('Close')||e.kind==='Funding'?usd(value,5):'—';
    return '<tr><td>'+utc(e.at)+'</td><td>'+esc(e.symbol)+'</td><td>'+esc(e.kind)+'</td><td>'+(e.units?fmt(e.units,4):'—')+'</td><td>'+(e.price?usd(e.price):'—')+'</td><td>'+(e.fee?usd(e.fee,4):'—')+'</td><td class="'+tone(value)+'">'+outcome+'</td><td>'+bp(e.signal?.model_id?Math.abs(e.signal.model_move_bp)-e.signal.model_threshold_bp:e.signal?.net_bp)+'</td><td>'+esc(e.note)+(e.return_bp!=null&&e.signal?' · '+esc(e.signal.gate):'')+'</td></tr>';
  }).join('')||'<tr><td colspan="9">No matching events yet.</td></tr>';
}
const bp=n=>Number.isFinite(n)?fmt(n)+' bp':'—';
const signed=n=>Number.isFinite(n)?(n>0?'+':'')+fmt(n):'—';
function meter(value,label,detail){
  const size=Math.min(1,Math.abs(value||0))*99;
  const x=value<0?100-size:101;
  return '<div class="reading"><b>'+label+'</b><svg width="100%" height="8" viewBox="0 0 200 8" preserveAspectRatio="none" aria-hidden="true">'+
    '<rect width="200" height="4" y="2" rx="2" fill="#263447"/><rect width="'+size+'" height="4" x="'+x+'" y="2" rx="1" fill="'+(value<0?'#ff8990':'#5de1bf')+'"/>'+
    '<path d="M100 0V8" stroke="#8192aa"/></svg><span>'+detail+'</span></div>';
}
function research(s){
  $('studies').innerHTML=(s.benchmarks||[]).flatMap(b=>b.account.markets.map(m=>({...m,engine:b.engine,enabled:b.enabled}))).map(m=>{
    const r=m.research,t=m.last_trial,active=m.adaptive;
    const stale=s.now-(r.updated||s.start)>180000;
    const label=!m.enabled?'Disabled':active?'Validated model':'Awaiting qualification';
    const result=score=>score?.valid?usd(score.net_usd)+' · '+score.trades+' trades':'—';
    const trial=t?.validation?.map((v,j)=>pair('Test '+(j+1)+' · model / baseline',result(v.candidate)+' / '+result(v.baseline))+
      (v.stressed_candidate?pair('Test '+(j+1)+' · stressed model',result(v.stressed_candidate)):'')).join('')||'';
    const horizons=(r.horizons||[]).map(v=>pair((v.hold_s<60?v.hold_s+'s':fmt(v.hold_s/60,1)+'m')+' training leader',
      v.candidates?result(v.training)+(v.invalid_replays?' · '+v.invalid_replays+' invalid':''):'Collecting labels')).join('');
    const groups=(r.families||[]).map(g=>pair(esc(g.family)+' experiments',g.evaluated+' evaluated · '+g.with_fills+' with fills · '+g.profitable_replays+' profitable')).join('');
    const formula=r.interaction==='linear'?'Linear':r.interaction?'Interaction with '+esc(r.interaction.replace('_',' ')):'—';
    const limits=active||m.units?bp(m.stop_bp)+' / '+bp(m.target_bp)+' / '+m.hold_s+'s':'Awaiting qualification';
    const current=active&&m.signal?.model_id?pair('Model move / threshold',bp(m.signal.model_move_bp)+' / '+bp(m.signal.model_threshold_bp)):'';
    return '<article class="box study"><div class="line"><h3>'+esc(m.asset)+' · '+(m.engine==='llm'?'LLM agent':'Deterministic')+'</h3><span class="tag '+(active?'profit':'')+'">'+label+'</span></div>'+
      '<div class="line"><span class="'+(stale?'loss':'')+'">'+(stale?'Research delayed':esc(m.coordinator_status||r.reason))+'</span><b>'+fmt(r.rows,0)+' / '+fmt(r.required,0)+'</b></div>'+
      '<progress aria-label="'+esc(m.asset)+' research samples" value="'+r.rows+'" max="'+r.required+'"></progress>'+
      pair('Active stop / target / hold',limits)+current+
      pair('Candidate formulas tested',fmt(r.candidates,0))+groups+
      pair('Training samples / labels',fmt(r.fitted,0)+' / '+fmt(r.labels,0))+
      pair('Training leader',formula)+pair('Training net',result(r.training))+
      (r.version>=4?pair('Training activity / profit',
        (r.training_activity_pass?'Pass':'Not met')+' / '+(r.training_profit_pass?'Pass':'Not met'))+
        pair('Activity requirement',r.minimum_training_trades+' training trades · '+r.minimum_test_trades+' per test')+
        pair('Activity coverage',r.required_active_quarters+' of 4 quarters per window')+horizons:'')+
      (r.family?pair('Candidate family',esc(r.family)):'')+
      (r.hold_s?pair('Candidate hold / cost buffer',r.hold_s+'s / '+bp(r.buffer_bp)):'')+
      pair('Last review',t?esc(t.reason)+' · '+utc(t.tested):'No completed trial')+trial+
      (t?.origin_tested?pair('Forward reviews',fmt(t.forward_reviews||0,0)+' · frozen model from '+utc(t.origin_tested)):'')+
      (active?pair('Model expires',utc(t.expires)+' UTC · reviews use 2h of fresh samples'):'')+'</article>';
  }).join('');
}
const blockerList=f=>(f?.blockers||[]).filter(v=>v.count>0).sort((a,b)=>b.count-a.count);
function funnelRows(f){
  if(!f)return '<p>Diagnostics unavailable for this checkpoint.</p>';
  const rows=[['Evaluations',f.evaluations],['Usable model inputs',f.usable_inputs],['Predictions above costs',f.predictions_above_costs],
    ['Entry signal checks',f.entry_signals],['Flat / eligible entry checks',f.entry_ready_checks],['Queued orders',f.entries_queued],
    ['Entry fills',f.entry_fills],['Completed trades',f.completed_trades]];
  return '<ol class="funnel-stages">'+rows.map(([label,n])=>'<li><span>'+label+'</span><b>'+fmt(n,0)+'</b></li>').join('')+'</ol>'+
    '<div class="funnel-blocks">'+blockerList(f).map(v=>pair(esc(v.label),fmt(v.count,0))).join('')+'</div>'+
    '<p class="muted">Cancelled '+fmt(f.entries_cancelled,0)+' · Rejected '+fmt(f.entries_rejected,0)+'</p>'+
    '<div class="funnel-blocks">'+['cancellation_reasons','rejection_reasons'].flatMap(kind=>Object.entries(f[kind]||{}).filter(([,n])=>n>0).map(([key,n])=>pair((kind==='cancellation_reasons'?'Cancelled: ':'Rejected: ')+esc(key.replaceAll('_',' ')),fmt(n,0)))).join('')+'</div>';
}
function opportunities(s){
  $('funnels').innerHTML=(s.benchmarks||[]).flatMap(b=>b.account.markets.map(m=>{
    const r=m.research,q=r.search,live=m.opportunity_funnel;
    const horizon=(r.horizons||[]).map(h=>{
      const d=h.search||{};
      return '<tr><td>'+h.hold_s+'s</td><td>'+fmt(d.requested,0)+'</td><td>'+fmt(d.insufficient_labels,0)+'</td><td>'+fmt(d.invalid_replays,0)+'</td><td>'+fmt(d.with_signals,0)+'</td><td>'+fmt(d.with_fills,0)+'</td><td>'+fmt(d.with_completed_trades,0)+'</td></tr>';
    }).join('');
    return '<article class="box opportunity"><div class="line"><h3>'+esc(m.asset)+' · '+(b.engine==='llm'?'LLM agent':'Deterministic')+'</h3><span class="tag">'+esc(live?.top_blocker_label||'Collecting')+'</span></div>'+
      '<h4>Live paper execution</h4>'+funnelRows(live)+
      '<h4>Latest training search · '+fmt(r.fitted,0)+' frames</h4>'+
      '<p>Requested '+fmt(q?.requested,0)+' · Evaluated '+fmt(q?.evaluated,0)+' · Insufficient labels '+fmt(q?.insufficient_labels,0)+' · Invalid replays '+fmt(q?.invalid_replays,0)+'</p>'+
      '<p>Candidates with fills '+fmt(q?.with_fills,0)+' · With completed trades '+fmt(q?.with_completed_trades,0)+' · Valid, positive net '+fmt(q?.profitable_replays,0)+'</p>'+
      funnelRows(q?.funnel)+'<div class="scroll"><table class="horizon-funnel"><thead><tr><th>Hold</th><th>Asked</th><th>No labels</th><th>Invalid</th><th>Signal</th><th>Fill</th><th>Closed</th></tr></thead><tbody>'+horizon+'</tbody></table></div>'+
      '<p class="muted">Horizon columns count candidates. Signal, fill and closed counts include invalid replays; profitability counts require a valid replay.</p></article>';
  })).join('');
  if($('candidate-details').open&&Date.now()-candidateFetched>15000)loadCandidates();
}
let candidateData=null,candidateFetched=0,candidatePending=false,candidateRequest=0;
async function loadCandidates(){
  if(candidatePending)return;
  candidatePending=true;candidateFetched=Date.now();
  const serial=++candidateRequest,engine=$('candidate-engine').value,symbol=$('candidate-symbol').value;
  $('candidate-status').textContent='Loading candidate results…';
  try{
    const d=await get('/api/research/candidates?engine='+encodeURIComponent(engine)+'&symbol='+encodeURIComponent(symbol));
    if(serial!==candidateRequest)return;
    candidateData=d;$('candidate-export').disabled=!d.candidate_audit?.length;
    $('candidate-status').textContent=d.state?'Waiting for a persisted training checkpoint.':
      'Run '+d.run+' · '+d.engine+' · '+d.symbol+' · '+fmt(d.fitted,0)+' training frames · through '+utc(d.split||d.through)+' UTC'+
      (d.evaluated?'': ' · Research incomplete; these results cannot supply a model');
    $('candidate-rows').innerHTML=(d.candidate_audit||[]).map(c=>{
      const t=c.training,f=t?.funnel;
      const cell=v=>'<td>'+v+'</td>';
      return '<tr>'+[c.candidate_id,esc(c.family||'microstructure')+' / '+esc(c.interaction)+' / '+c.buffer_bp+' bp / '+c.stop_scale+' stop',c.hold_s+'s',c.labels,
        esc(c.status),fmt(f?.usable_inputs,0),fmt(f?.predictions_above_costs,0),fmt(f?.entry_signals,0),fmt(f?.entries_queued,0),
        fmt(f?.entry_fills,0),fmt(f?.completed_trades,0),fmt(f?.entries_cancelled,0)+' / '+fmt(f?.entries_rejected,0),
        usd(t?.net_usd,4),!c.evaluated?'Insufficient fitting labels':'<details class="candidate-blocks"><summary>'+esc(f?.top_blocker_label)+(t?.valid?'':' / '+esc(t?.invalid_reason))+'</summary>'+blockerList(f).map(v=>'<p>'+esc(v.label)+': '+fmt(v.count,0)+'</p>').join('')+'</details>'].map(cell).join('')+'</tr>';
    }).join('')||'<tr><td colspan="14">No candidate results yet.</td></tr>';
  }catch{
    if(serial===candidateRequest){candidateData=null;$('candidate-export').disabled=true;$('candidate-rows').innerHTML='';$('candidate-status').textContent='Candidate results unavailable. Retry to load current results.';}
  }finally{candidatePending=false;}
}
function changeCandidate(){
  candidateRequest++;candidateData=null;candidateFetched=0;$('candidate-export').disabled=true;$('candidate-rows').innerHTML='';
  if(!candidatePending)loadCandidates();
}
$('candidate-engine').onchange=changeCandidate;$('candidate-symbol').onchange=changeCandidate;
$('candidate-refresh').onclick=()=>loadCandidates();
$('candidate-details').ontoggle=()=>{if($('candidate-details').open)loadCandidates();};
$('candidate-export').onclick=()=>{
  if(!candidateData)return;
  const d=candidateData,keys=['run','engine','symbol','candidate_id','family','hold_s','interaction','buffer_bp','stop_scale','labels','status','valid','net_usd','invalid_reason','evaluations','usable_inputs','predictions_above_costs','entry_signals','entries_queued','entry_fills','completed_trades','entries_cancelled','entries_rejected','top_blocker'];
  const records=(d.candidate_audit||[]).map(c=>({...c,...c.training,...c.training?.funnel,run:d.run,engine:d.engine,symbol:d.symbol}));
  const csv=[keys.join(','),...records.map(row=>keys.map(k=>'"'+String(row[k]??'').replaceAll('"','""')+'"').join(','))].join('\n');
  const link=document.createElement('a');link.href=URL.createObjectURL(new Blob([csv],{type:'text/csv'}));
  link.download='meridian-candidates-'+d.engine+'-'+d.symbol+'-run-'+d.run+'.csv';link.click();setTimeout(()=>URL.revokeObjectURL(link.href),1000);
};
function signals(s){
  $('signals-time').textContent='Dashboard · '+utc(s.now)+' UTC';
  $('checks').innerHTML=s.markets.map(m=>[m.above_cost,m.below_cost].map((v,k)=>
    '<tr><td>'+esc(m.asset)+'</td><td>'+(k?'≤ 0 bp':'> 0 bp')+'</td><td>'+v.completed+(v.pending?' + 1 pending':'')+
    '</td><td>'+bp(v.projected_bp)+'</td><td class="'+tone(v.return_bp)+'">'+bp(v.return_bp)+'</td><td>'+
    (v.completed?pct(100*v.positive/v.completed,1):'—')+'</td><td>'+v.missed+'</td></tr>').join('')).join('');
  const row=(name,hint,fn)=>'<div class="signal-row"><div class="measure"><b>'+name+'</b><span>'+hint+'</span></div>'+
    s.markets.map(m=>fn(m.signal||{},m)).join('')+'</div>';
  const ms=t=>Number.isFinite(t)?fmt(t,0)+' ms':'—';
  const side=r=>r.side>0?'Long':r.side<0?'Short':'No direction';
  $('matrix').innerHTML=row('Net opportunity','Baseline move − costs',(r,m)=>{
    const estimate=r.net_bp!=null?bp(r.gross_bp)+' − '+bp(r.cost_bp):!m.ready?'Feed unavailable':!r.side?'Waiting for flow':'Waiting for history';
    return '<div class="estimate"><b>'+esc(m.asset)+' <small>'+side(r)+'</small></b><strong class="'+tone(r.net_bp)+'">'+bp(r.net_bp)+'</strong>'+
      '<span>'+estimate+'</span><span class="accent">'+esc(m.adaptive?'Baseline reference':r.gate||m.gate)+'</span></div>';
  })+row('Liquidity depletion','Ask loss − bid loss · top five levels',r=>{
    const v=r.depletion_per_s;
    return meter(v,v==null?'—':pct(v*100,1)+'/s',v>0?'Asks thinning':v<0?'Bids thinning':v===0?'Balanced':'Waiting for depth');
  })+row('Price impact','Buy − sell · equal size',r=>meter(r.impact_bp, bp(r.impact_bp),'Buy '+bp(r.buy_impact_bp)+' / Sell '+bp(r.sell_impact_bp)))+
  row('Trade absorption','Aggressive volume with little movement',r=>{
    const v=r.absorption;
    return meter(-v,v==null?'—':pct(100*Math.abs(v),1),v>0?'Buys absorbed':v<0?'Sells absorbed':v===0?'No absorption':'Waiting for flow');
  })+row('BTC–ETH lead-lag','Peer move still unmatched',(r,m)=>meter(r.peer_gap_bp/3,bp(r.peer_gap_bp),r.peer_gap_bp==null?'Waiting for both books':
    r.peer_gap_bp===0?'No gap':(m.asset==='BTC'?'ETH':'BTC')+(r.peer_gap_bp>0?' led up':' led down')))+
  row('Book recovery','Bid vs ask refill speed',r=>meter(r.recovery,signed(r.recovery),r.recovery==null?'No recent shock':
    'Bid '+ms(r.bid_refill_ms)+' / Ask '+ms(r.ask_refill_ms)));
}
$('filter').onchange=ledger;
$('account-filter').onchange=ledger;
$('export').onclick=()=>{
  const keys=['at','symbol','kind','request_id','units','price','fee','pnl','return_bp','note'];
  const metrics=['at','side','gate','depletion_per_s','impact_bp','absorption','peer_gap_bp','recovery','bid_refill_ms','ask_refill_ms','gross_bp','cost_bp','net_bp','model_id','model_move_bp','model_threshold_bp'];
  const columns=keys.concat(metrics.map(k=>'signal_'+k));
  const csv=[columns.join(','),...shown.map(row=>keys.map(key=>row[key]).concat(metrics.map(k=>row.signal?.[k])).map(value=>'"'+String(value??'').replaceAll('"','""')+'"').join(','))].join('\n');
  const a=document.createElement('a');
  a.href=URL.createObjectURL(new Blob([csv],{type:'text/csv'}));
  a.download='meridian-'+$('account-filter').value+'-run-'+last.run+'.csv';a.click();setTimeout(()=>URL.revokeObjectURL(a.href),1000);
};
async function get(url){
  const res=await fetch(url,{signal:AbortSignal.timeout(3500)});
  if(!res.ok)throw Error();
  return res.json();
}
async function tick(){
  try{
    const s=await get('/api/state');
    if(last&&s.run===last.run&&last.now===s.now&&Date.now()-updated>5000)throw Error();
    if(!last||s.now!==last.now)updated=Date.now();
    render(s);
  }catch{
    $('live').textContent='Offline';$('live').className='loss';
    $('error').hidden=false;$('error').textContent='Engine data unavailable. Displayed values may be stale.';
  }
  setTimeout(tick,1000);
}
let updated=0;
window.addEventListener('resize',plot);
tick();
