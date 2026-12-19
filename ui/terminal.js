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
let last,options,points=[],shown=[];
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
      '</div><div class="position">'+pos+'<br>Margin '+usd(m.initial)+' · Funding '+usd(m.funding,6)+'</div></article>';
  }).join('');
  $('limits').textContent='Taker fee '+s.fee_bp+' bp per side, '+s.slip_bp+' bp slippage plus adverse tick rounding and depth impact. Orders wait at least '+s.delay_ms+' ms. Each position is capped at '+usd(s.max_trade,0)+' with a '+pct(s.risk_pct)+' risk budget. Stops at 24 bp, target at 45 bp, maximum hold 180 seconds. Gaps can increase losses.';
  ledger();
}
function ledger(){
  const filter=$('filter').value;
  shown=[...(last?.events||[])].reverse().filter(e=>filter==='all'||(filter==='fills'?e.price>0:filter==='funding'?e.kind==='Funding':e.kind==='Observation'));
  $('events').innerHTML=shown.map(e=>{
    const value=e.return_bp??e.pnl;
    const outcome=e.return_bp!=null?fmt(value)+' bp':e.kind.startsWith('Close')||e.kind==='Funding'?usd(value,5):'—';
    return '<tr><td>'+utc(e.at)+'</td><td>'+esc(e.symbol)+'</td><td>'+esc(e.kind)+'</td><td>'+(e.units?fmt(e.units,4):'—')+'</td><td>'+(e.price?usd(e.price):'—')+'</td><td>'+(e.fee?usd(e.fee,4):'—')+'</td><td class="'+tone(value)+'">'+outcome+'</td><td>'+esc(e.note)+'</td></tr>';
  }).join('')||'<tr><td colspan="8">No matching events yet.</td></tr>';
}
function chain(){
  if(!options?.asof){$('chain-time').textContent='Waiting for reference data';return}
  const {asof}=options,asset=$('asset').value;
  const stale=last.now-asof>125000;
  $('chain-time').textContent=(stale?'Stale · ':'')+options.chain.length+' contracts · '+utc(asof)+' UTC';
  $('chain-time').className=stale?'loss':'';
  const series=options.chain.filter(x=>x.asset===asset&&x.expiry>last.now);
  const expiry=$('expiry'),old=Number(expiry.value),dates=[...new Set(series.map(x=>x.expiry))].sort((a,b)=>a-b);
  expiry.innerHTML=dates.map(t=>'<option value="'+t+'">'+new Date(t).toISOString().slice(0,16).replace('T',' ')+' UTC</option>').join('');
  if(dates.includes(old))expiry.value=String(old);
  const selected=series.filter(x=>x.expiry===Number(expiry.value));
  const nearest=[...selected].sort((a,b)=>Math.abs(a.distance_pct)-Math.abs(b.distance_pct))[0];
  const atm=selected.filter(x=>x.strike===nearest?.strike&&x.iv!=null);
  const oi=type=>selected.filter(x=>x.type===type).reduce((v,x)=>v+(x.oi??0),0);
  const call=oi('call'),put=oi('put');
  $('stats').innerHTML=metric('Index',usd(nearest?.index),asset+' / USD')+
    metric('Near-ATM IV',atm.length?pct(100*atm.reduce((v,x)=>v+x.iv,0)/atm.length,1):'—','Strike '+usd(nearest?.strike))+
    metric('Put / call OI',call?fmt(put/call):'—','Selected expiry')+
    metric('Open interest',fmt(call+put,1),selected.length+' contracts');
  const type=$('type').value;
  $('rows').innerHTML=selected.filter(x=>!type||x.type===type).sort((a,b)=>a.strike-b.strike||a.type.localeCompare(b.type)).map(x=>{
    const cells=[usd(x.strike),x.type,x.mark==null?'—':usd(x.mark,4),x.iv==null?'—':pct(x.iv*100,1),fmt(x.delta,4),fmt(x.gamma,6),fmt(x.theta),fmt(x.vega),fmt(x.rho),fmt(x.oi,3),fmt(x.volume,3)];
    return '<tr>'+cells.map(t=>'<td>'+esc(t)+'</td>').join('')+'</tr>';
  }).join('')||'<tr><td colspan="11">No contracts for this selection.</td></tr>';
}
$('filter').onchange=ledger;
for(const name of ['asset','type','expiry'])$(name).onchange=chain;
$('export').onclick=()=>{
  const keys=['at','symbol','kind','units','price','fee','pnl','return_bp','note'];
  const csv=[keys.join(','),...shown.map(row=>keys.map(key=>'"'+String(row[key]??'').replaceAll('"','""')+'"').join(','))].join('\n');
  const a=document.createElement('a');
  a.href=URL.createObjectURL(new Blob([csv],{type:'text/csv'}));
  a.download='meridian-run-'+last.run+'.csv';a.click();setTimeout(()=>URL.revokeObjectURL(a.href),1000);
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
    if(!options||s.options_asof!==options.asof){
      try{options=await get('/api/options');chain()}catch{$('chain-time').textContent='Options update unavailable'}
    }else if(options.asof&&s.now-options.asof>125000) chain();
  }catch{
    $('live').textContent='Offline';$('live').className='loss';
    $('error').hidden=false;$('error').textContent='Engine data unavailable. Displayed values may be stale.';
  }
  setTimeout(tick,1000);
}
let updated=0;
window.addEventListener('resize',plot);
tick();
