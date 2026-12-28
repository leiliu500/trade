// Imported on first visit. The paper worker continues independently of this view.
const assets = ['SPY','QQQ','BTC','ETH','SOL'];
const titles = {
  SPY:'Put credit spread', QQQ:'Asymmetric iron condors',
  BTC:'Funding carry', ETH:'Funding carry with liquidation limits', SOL:'Extreme funding'
};
const labels = {
  FCR:'Funding coverage', FEQ:'Funding rank', OICV:'Crowding veto', LDVU:'Liquidation distance in volatility units',
  MBDF:'Basis drag / funding', FSS:'Receiving / paying streak', NFC:'Net funding coverage', MFD:'Divergence alarm',
  LSE:'Adverse liquidation share', LSE_other:'Opposite liquidation share', FEG:'Extreme funding',
  FDBF:'Funding drag / margin', PDF:'Price risk used', GLB:'Ten planned losses', LHM:'Liquidation headroom',
  hourly_rate:'Hourly funding', annual:'Annualized receiving rate', sigma:'24h mark volatility',
  oi_change:'1h open interest change', at_cap:'Hours at funding cap', planned_loss:'Planned loss',
  TVER:'Theta / absolute vega', CWF:'Credit / width', TSID:'Term inversion', SPR:'Skew payment',
  EIP:'Implied event move', TSA:'Two-sided skew', NGS:'Near-expiry gamma share',
  SSRR:'Surface shock / capital', PCF:'Profit captured', PGL:'Delta · gamma · vega · loss / equity',
  'PGL max loss':'Expiry loss / equity', 'PGL vega':'Vega / equity', 'PGL gamma':'Gamma / equity',
  'PGL delta':'Delta / equity', margin:'Isolated margin', liquidation:'Model liquidation price',
  basis:'Mark–index basis', accrued_funding:'Accrued funding'
};
const percentages = new Set(['FEQ','LSE','LSE_other','FDBF','PDF','GLB','hourly_rate','annual','sigma',
  'oi_change','CWF','TSID','EIP','TSA','NGS','SSRR','PCF','basis','PGL max loss']);
const dollars = new Set(['margin','liquidation','planned_loss','accrued_funding']);
const el = id => document.getElementById('research-'+id);
const html = value => String(value??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const usd = new Intl.NumberFormat('en-US',{style:'currency',currency:'USD'});
const money = v => Number.isFinite(v)?usd.format(v):'—';
const stamp = v => new Date(v).toISOString().slice(0,19).replace('T',' ');
const pct = v => (100*v).toFixed(1)+'%';
const amount = v => `<span class="${v>0?'positive':v<0?'negative':''}">${money(v)}</span>`;
const stat = (key, value) => `<div class="kv"><dt>${html(key)}</dt><dd>${value}</dd></div>`;
const rate = s => s.closed ? pct(s.wins/s.closed) : '—';
let chosen='SPY', report, timer, controller;

function metric(key,value){
  if(value==null)return '—';
  if(Array.isArray(value))return value.map(x=>metric('',x)).join(' · ');
  if(typeof value==='boolean')return value?'Yes':'No';
  if(typeof value!=='number')return html(value);
  if(dollars.has(key))return money(value);
  if(percentages.has(key))return (100*value).toFixed(key==='hourly_rate'?5:2)+'%';
  return Number(value.toPrecision(5)).toLocaleString('en-US',{maximumFractionDigits:7});
}
function readings(data){
  return Object.entries(data).map(([k,v])=>{
    const [,tenor,key]=k.match(/^(?:(\d+d) )?(.+)$/);
    const name=labels[key]||key;
    const prefix=tenor?tenor+' · ':'';
    return stat(prefix+(/^[A-Z]+$/.test(key)?name+' ('+key+')':name),metric(key,v));
  }).join('');
}

function cells(s,side){
  return `<td data-label="${side}">${amount(s.closed?s.net:null)}</td><td>${s.wins} / ${s.closed}</td><td>${rate(s)}</td>`;
}
function showAsset(){
  const b=report.assets[chosen], p=b.position;
  for(const button of el('rows').querySelectorAll('button')){
    button.setAttribute('aria-pressed',button.dataset.asset===chosen);
  }
  const existing=b.existing,results=b.results;
  const state=p?'Open':b.halted?'Halted':b.pending?'Pending':'Flat';
  el('detail').innerHTML=`
    <div class="section-head"><div><div class="eyebrow">${html(b.strategy)}</div><h2>${titles[chosen]}</h2></div>
      <span class="tag">${state}</span></div>
    <p class="decision">${html(b.reason)}</p>
    ${p?`<div class="research-position">${html(p.instrument)}<br>Size ${metric('',p.qty??p.size)} · Opened ${stamp(p.at)} UTC
        ${p.stop?` · Stop ${money(p.stop)}`:''} · Open net ${amount(b.marked)}</div>`:''}
    <p>${b.samples} observations · ${b.gaps} data gaps${b.at?' · Last observation '+stamp(b.at)+' UTC':''}</p>
    ${b.uncertain?'<p class="caution">Coverage interrupted while open. Comparison withheld.</p>':''}
    ${chosen==='SOL'?'<p class="caution">A price gap can skip the stop and consume the full posted margin, even with headroom.</p>':''}
    <dl>${readings(b.metrics)}</dl>`;
  function pair(name,key){
    const value=(s)=>s.closed?amount(s[key]):'—';
    return `<tr><th scope="row">${name}</th><td>${value(results)}</td><td>${value(existing)}</td></tr>`;
  }
  el('stats').innerHTML=`<div class="section-head"><h2>${chosen} · Closed trade breakdown</h2></div>
    <table class="costs"><thead><tr><th>Window</th><th>Research</th><th>NOVA</th></tr></thead><tbody>
    ${pair('Gross P&L','gross')}
    <tr><th>Fees paid</th><td>${money(results.closed?results.fees:null)}</td><td>${money(existing.closed?existing.fees:null)}</td></tr>
    ${pair('Funding','funding')}${results.adjustment?pair('Margin adjustment','adjustment'):''}
    ${pair('Net P&L','net')}
    <tr><th>Net per close</th><td>${amount(results.closed?results.net/results.closed:null)}</td>
      <td>${amount(existing.closed?existing.net/existing.closed:null)}</td></tr></tbody></table>
    <dl>${stat('Research starting capital',money(b.capital))}
      ${stat('Research peak drawdown',b.samples?pct(b.drawdown):'—')}</dl>
    <p class="lifetime">NOVA lifetime · for context only</p>
    <p>${b.lifetime.closed} closed · ${rate(b.lifetime)} win rate · ${amount(b.lifetime.closed?b.lifetime.net:null)} net</p>`;
  el('ledger-title').textContent=chosen+' · Recent research closes';
  el('ledger').innerHTML=b.recent.length?`<div class="table-scroll"><table>
     <thead><tr><th>Closed</th><th>Structure</th><th>Size</th><th>Gross</th><th>Fees</th><th>Funding</th><th>Net</th><th>Exit</th></tr></thead>
     <tbody>${b.recent.map(t=>`<tr><td>${stamp(t.at)}</td><td class="instrument">${html(t.instrument)}</td><td>${metric('',t.qty)}</td>
      <td>${amount(t.gross)}</td><td>${money(t.fees)}</td><td>${amount(t.funding)}</td><td>${amount(t.net)}</td><td>${html(t.reason)}</td></tr>`).join('')}</tbody>
     </table></div>`:'<p class="empty">No research trades have closed for '+chosen+' in this window.</p>';
}

function draw(data){
  const focus=document.activeElement?.dataset?.asset;
  const message=el('message');
  report=data;
  const stale=Date.now()-report.end>150000;
  message.textContent=stale?'This snapshot is stale. Results are frozen at the last successful update.':'';
  message.hidden=!stale;
  el('window').textContent=stamp(data.start)+' – '+stamp(data.end);
  const paired=assets.filter(a=>data.assets[a].difference!=null).length;
  el('paired').textContent=paired+' / 5 WITH RESULTS ON BOTH SIDES';
  el('rows').innerHTML=assets.map(a=>{
    const b=data.assets[a];
    return `<tr><th scope="row"><button data-asset="${a}" aria-pressed="${a===chosen}">${a}</button></th>
      ${cells(b.results,'Research')}${cells(b.existing,'NOVA')}
      <td data-label="Difference">${amount(b.difference)}</td></tr>`;
  }).join('');
  const c=data.costs;
  el('costs').textContent=`Research fills use the displayed bid or ask, ${c.slip*10000} bps of adverse slippage, ${c.fee*10000} bps per perpetual side and ${money(c.option_fee)} per option contract per side. AI and hosting expenses are excluded.`;
  showAsset();
  el('data').hidden=false;
  if(assets.includes(focus))el('rows').querySelector(`[data-asset="${focus}"]`).focus({preventScroll:true});
}

el('rows').addEventListener('click',e=>{
  const key=e.target.closest('button')?.dataset.asset;
  if(assets.includes(key)){chosen=key;showAsset();}
});

async function refresh(){
  const request=new AbortController();
  controller=request;
  const timeout=setTimeout(()=>request.abort(),8000);
  try{
    const response=await fetch('/api/research',{cache:'no-store',signal:request.signal});
    if(!response.ok)throw Error('Report unavailable');
    const data=await response.json();
    if(data.revision!=='native-v1'||!assets.every(a=>data.assets?.[a]?.results&&data.assets[a].existing))throw Error('Incomplete report');
    if(controller===request)draw(data);
  }catch{
    if(controller===request){
      el('message').textContent=report?'Update failed. Showing the last available snapshot.':'Research worker unavailable. No comparison data yet. Retrying automatically.';
      el('message').hidden=false;
    }
  }finally{
    clearTimeout(timeout);
    if(controller===request)timer=setTimeout(refresh,15000);
  }
}
export function setVisible(visible){
  clearTimeout(timer);
  controller?.abort();
  controller=null;
  if(visible)refresh();
}
