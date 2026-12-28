// Draws, number generation, coverage, prize counts and scenarios come from C.
// Only the user's saved lines and manual comparisons live in this browser.
const el=id=>document.getElementById(id);
const storageKey='nova.lottery.saved.v1';
const format=n=>n.toLocaleString('en-US');
const dollars=n=>n.toLocaleString('en-US',{style:'currency',currency:'USD',maximumFractionDigits:0});
const usd=n=>n.toLocaleString('en-US',{style:'currency',currency:'USD'});
const pct=x=>(100*x).toFixed(2)+'%';
const pad=n=>String(n).padStart(2,'0');
const clock=m=>`${Math.floor(m/60)%12||12}:${pad(m%60)} ${m<720?'AM':'PM'}`;
const iso=key=>String(key).replace(/^(\d{4})(\d\d)(\d\d)$/,'$1-$2-$3');
const dateLabel=new Intl.DateTimeFormat('en-US',{timeZone:'UTC',weekday:'short',month:'short',day:'numeric',year:'numeric'});
const date=key=>dateLabel.format(Date.parse(iso(key)));
const shortDate=key=>date(key).replace(/, \d{4}$/,'');
const label=(k,v)=>`<div class="kv"><dt>${k}</dt><dd>${v}</dd></div>`;
const choices=()=>report.games.find(g=>g.id===selected);
const official=g=>`<a href="https://www.calottery.com/en/draw-games/${g.id}" target="_blank" rel="noopener noreferrer">Official results ↗</a>`;
const methods=new Map([['splitmix64-v1','Earlier SplitMix64 pick'],['bands-v1','Earlier band pick'],
  ['sum-v1','Earlier sum pick'],['span-v1','Earlier span pick'],['balanced','Earlier balanced pick']]);
let saved=[],report,upcoming,selected,loaded=false,visible=false,example=false,view='picks',timer,request;

function balls(g,line){
  const main=line.slice(0,5).map(n=>`<span>${pad(n)}</span>`).join('');
  return `<div class="balls">${main}<span class="special" aria-label="${g.label} ${line[5]}">${pad(line[5])}</span></div>`;
}
function valid(g,numbers,bonus){
  return g&&Array.isArray(numbers)&&numbers.length===5&&numbers.every((n,i)=>
    Number.isInteger(n)&&n>0&&n<=g.main&&(!i||n>numbers[i-1]))&&
    Number.isInteger(bonus)&&bonus>0&&bonus<=g.bonus;
}
function temporary(){
  el('lottery-storage').textContent='Browser storage unavailable. Changes last only on this page.';
}
function load(){
  try{
    const data=JSON.parse(localStorage.getItem(storageKey)||'[]');
    saved=Array.isArray(data)?data.filter(p=>{
      const g=report.games.find(g=>g.id===p?.id);
      return g&&typeof p.date==='string'&&/^\d{4}-\d{2}-\d{2}$/.test(p.date)&&Number.isFinite(Date.parse(p.date))&&
        valid(g,p.numbers,p.bonus);
    }):[];
  }catch{temporary();}
}
function exists(g,line){
  return saved.some(p=>p.id===g.id&&p.date===iso(g.date)&&p.bonus===line[5]&&p.numbers.every((n,i)=>n===line[i]));
}
function persist(){
  try{localStorage.setItem(storageKey,JSON.stringify(saved));}catch{temporary();}
  renderSaved();
  saveState();
}
function saveState(){
  if(!report||view!=='picks')return;
  const g=choices(),all=el('save-set');
  if(!all)return;
  let count=0;
  for(const button of el('lottery-lines').querySelectorAll('[data-save]')){
    const i=Number(button.dataset.save),has=exists(g,g.lines[i]);
    button.disabled=has;
    button.textContent=has?'Saved':'Save';
    button.setAttribute('aria-label',`${has?'Saved':'Save'} line ${i+1}`);
    if(has)count++;
  }
  all.disabled=count===g.lines.length;
  all.textContent=all.disabled?'All saved':count?`Save remaining ${g.lines.length-count}`:`Save all ${g.lines.length}`;
}
function save(index){
  const g=choices();
  const lines=(index===undefined?g.lines:[g.lines[index]]).filter(line=>!exists(g,line));
  saved.unshift(...lines.map(line=>({id:g.id,date:iso(g.date),method:g.method,
    numbers:line.slice(0,5),bonus:line[5]})));
  persist();
}
function compare(form,p){
  const g=report.games.find(game=>game.id===p.id);
  const parts=form.elements.result.value.trim().split(/[\s,]+/);
  const numbers=parts.slice(0,5).map(Number).sort((a,b)=>a-b);
  const bonus=Number(parts[5]),output=form.querySelector('output');
  if(parts.length!==6||!parts.every(n=>/^\d{1,2}$/.test(n))||!valid(g,numbers,bonus)){
    output.textContent=`Enter five different numbers from 1–${g.main}, then the ${g.label} from 1–${g.bonus}.`;
    return;
  }
  const matches=numbers.filter(n=>p.numbers.includes(n)).length,hit=p.bonus===bonus;
  const tier=g.tiers.find(t=>t.matches===matches&&t.bonus===hit);
  output.textContent=`${matches} of 5 main numbers matched · ${g.label} ${hit?'matched':'missed'} · ${tier?'Prize pattern matched. Check official results.':'No prize pattern.'}`;
}
function renderSaved(){
  el('saved-count').textContent=`${saved.length} SAVED`;
  el('saved-picks').innerHTML=saved.map((p,i)=>{
    const g=(upcoming||report).games.find(game=>game.id===p.id);
    return `<div class="saved-row" data-game="${g.id}">
      <div><strong>${g.name}</strong><p>${date(p.date)}</p><p>${p.method===g.method?g.algorithm:methods.get(p.method)||'Random pick'}</p></div>
      ${balls(g,[...p.numbers,p.bonus])}
      <button type="button" data-remove="${i}" aria-label="Remove ${g.name} pick ${i+1}">Remove</button>
      <details class="check-result" ${p.date>=iso(g.date)?'hidden':''}>
        <summary>Check against official numbers</summary>
        <form>
          <label>Five main numbers, then the ${g.label}, with spaces or commas
            <input name="result" autocomplete="off" required maxlength="48">
          </label>
          <button type="submit">Check pick</button>
          <output></output>
        </form>
      </details>
    </div>`;
  }).join('')||'<p class="empty">Use Save on any line to keep it here for the draw.</p>';
}

function gameCards(){
  el('lottery-games').innerHTML=report.games.map(g=>`
    <button id="${g.id}" data-game="${g.id}" type="button" aria-pressed="${selected===g.id}" aria-controls="lottery-detail">
      <span class="game-title"><strong>${g.name}</strong><span>$${g.price} / play</span></span>
      <span class="jackpot">${g.model?dollars(g.model.jackpot):'Pending'} <small>est. jackpot</small></span>
      <span class="draw-date">${shortDate(g.date)} · ${clock(g.draw)} PT</span>
      <span class="game-method">${g.algorithm}</span>
    </button>`).join('');
}

function wheel(g){
  const w=g.wheel;
  return `<div class="play-stats">
    <div>Pool size<strong>${w.pool.length} numbers</strong></div>
    <div>${w.lines.length} plays<strong>${dollars(w.cost)}</strong></div>
    <div>All 5 in pool<strong>≈ 1 in ${format(Math.round(w.condition_one_in))}</strong></div>
  </div>
  <p class="pool">${w.pool.join(' · ')}</p>
  <p>If all five winning mains fall in the pool, at least one row matches four or more. The condition covers ${format(w.pool_sets)} of ${format(g.main_sets)} possible main sets.</p>
  <p>These rows cover every four-number subset of the pool. The Schönheim lower bound for that stronger condition is ${w.four_subset_bound} rows. Each play still needs a separate ${g.label} from 1–${g.bonus}.</p>
  <ol class="wheel-list">${w.lines.map(a=>`<li>${a.map(pad).join('  ·  ')}</li>`).join('')}</ol>`;
}

function lines(g){
  if(!g.lines.length)return `<div class="pending"><strong>Waiting for the ${shortDate(g.previous_date)} result</strong>
    <p>Powerball checks for a repeat of the previous winning line. This view will retry automatically.</p>${official(g)}</div>`;
  const n=g.lines.length,w=g.wheel;
  const description={
    'mega-millions':`<p>These ten lines cover ${g.covered_fours} distinct groups of four mains. The selection stays the same for each draw.</p>`,
    'powerball':`<p>Starting at k = ${g.start_index}, the sequence accepted ten of ${g.examined} candidates. Each line shows its index k.</p>`,
    'superlotto-plus':`<p class="pool">${w.pool.join(' · ')}</p>
      <p>These ${n} lines form the complete wheel. If all five winning mains fall in this pool (about 1 in ${format(Math.round(w.condition_one_in))} draws), at least one line matches four or more mains. The Mega Number is separate.</p>`
  };
  return `<div class="play-stats">
    <div>${n} plays<strong>${dollars(g.set_cost)}</strong></div>
    <div>Jackpot coverage<strong>${n} / ${format(g.outcomes)}</strong></div>
    <div>Method<strong>${g.algorithm}</strong></div>
  </div>
  ${description[g.id]}
  <div class="line-head"><span>#</span><span>Five mains · 1–${g.main}</span><span>${g.label} · 1–${g.bonus}</span></div>
  <ol class="line-list"${n>10?' tabindex="0" aria-label="All wheel lines"':''}>${g.lines.map((a,i)=>`<li><span class="line-id">${pad(i+1)}</span>
    <div class="ticket">${balls(g,a)}${g.indices?`<span class="sequence-index">k ${g.indices[i]}</span>`:''}</div>
    <button type="button" data-save="${i}">Save</button></li>`).join('')}</ol>
  <div class="set-tools"><span>≈ 1 in ${format(Math.round(g.set_one_in))} for all ${n} lines</span>
    <button id="save-set" type="button">Save all ${n}</button></div>`;
}

function renderLines(){
  const g=choices();
  el('lottery-lines').innerHTML=`<div class="section-head">
    <div><h2>${g.name}</h2><p>${date(g.date)} · ${clock(g.draw)} PT</p>
      ${g.closed?'<strong class="closed-note">Entries closed for this draw</strong>':''}</div>
    ${g.id==='superlotto-plus'?`<span class="small-label">WHEEL · ${g.lines.length} LINES</span>`:`<div class="view-switch" role="group" aria-label="Number sets">
      <button type="button" data-view="picks" aria-pressed="${view==='picks'}">Draw lines</button>
      <button type="button" data-view="wheel" aria-pressed="${view==='wheel'}">Wheel · ${g.wheel.lines.length}</button>
    </div>`}
  </div>
  ${view==='picks'?lines(g):wheel(g)}
  <div class="entry-time"><span>${g.days.map(d=>['Sun','Mon','Tue','Wed','Thu','Fri','Sat'][d]).join(' · ')}
  &nbsp; / &nbsp; ${g.closed?'Entries closed for this draw':`Entry closes at ${clock(g.close)} PT`} · $${g.price} per play</span>${official(g)}</div>`;
  saveState();
}

function shares(g,m){
  if(!m.tier_shares)return '';
  return `<details class="pool-shares"><summary>Co-winners and shares for all nine tiers</summary>
    <p>For each tier, λ equals other plays × tier outcomes / ${format(g.outcomes)}. The share is the average fraction of that tier’s prize pool you would keep if you win it.</p>
    <div class="table-scroll"><table><thead><tr><th>Match</th><th>Co-winners (λ)</th><th>Pool share</th></tr></thead>
      <tbody>${m.tier_shares.map((row,i)=>`<tr><th scope="row">${g.tiers[i].matches}${g.tiers[i].bonus?' + Mega':''}</th>
        <td>${row.lambda.toLocaleString('en-US',{maximumFractionDigits:4})}</td>
        <td>${row.share.toLocaleString('en-US',{style:'percent',maximumSignificantDigits:4})}</td></tr>`).join('')}</tbody>
    </table></div></details>`;
}

function returns(g,m,custom=false){
  if(!m)return '<p>Jackpot estimate pending. Enter an amount below to try a scenario.</p>';
  const mm=m.multiplier>1,only=m.jackpot_only;
  const note=only?'Only the jackpot is counted. Other California prizes vary by draw.':
    'Lower prizes use national amounts as estimates. California payouts vary with sales and winners.';
  return `<div class="return-grid">
    <div><span>${only?'Jackpot EV':'Expected return'}</span><strong>${usd(m.expected_return)}</strong></div>
    <div><span>Play cost</span><strong>${usd(g.price)}</strong></div>
    <div><span>${only?'After cost¹':'Net per play'}</span><strong class="${m.net<0?'negative':''}">${usd(m.net)}</strong></div>
  </div>
  <p class="model-note">${only?'¹ ':''}${note}</p>
  <dl>${label('Assumed other plays',format(m.sales))}
    ${label('Sole winner if you win',pct(m.sole))}
    ${label('Expected share if you win',pct(m.share))}</dl>
  ${shares(g,m)}
  <details class="model-math"><summary>Break-even jackpots and calculations</summary>
    <p>This scenario uses ${dollars(m.jackpot)} in annuity payments. It assumes uniform choices and a Poisson number of other winners. Sales stay fixed and taxes are excluded.</p>
    <p>λ = sales / outcomes = ${m.lambda.toFixed(6)}. The sole-winner probability is e<sup>−λ</sup>. The expected share is (1 − e<sup>−λ</sup>) / λ, or 1 with zero sales.</p>
    <dl>
      ${label('Jackpot return after splits','$'+m.jackpot_ev.toFixed(5))}
      ${m.cash?label('Cash option',dollars(m.cash))+label('Cash jackpot return','$'+m.cash_jackpot_ev.toFixed(5))+label('Cash return with credited tiers',usd(m.cash_return)):''}
      ${only?'':label('Base lower tiers','$'+m.base_lower.toFixed(5))}
      ${mm?label('Mean multiplier (approx.)',m.multiplier.toFixed(4)+'×')+label('Multiplier range',`${m.multiplier_min.toFixed(3)}–${m.multiplier_max.toFixed(3)}×`)+
          label('Lower tier range',`$${m.lower_min.toFixed(4)}–$${m.lower_max.toFixed(4)}`)+
          label('Adjusted lower tiers','$'+m.lower.toFixed(5))+label('Upper estimate without splits','$'+m.no_split_upper.toFixed(5))+
          label('Total before multiplier',usd(m.base_return)):''}
    </dl>
    <h3>Break-even annuity</h3>
    <dl>${label('Jackpot alone, no split',dollars(m.no_split_break_even))}
      ${label('Jackpot alone, with splits',dollars(m.jackpot_break_even))}
      ${mm?label('With base lower tiers',dollars(m.base_break_even)):''}
      ${only?'':label(mm?'With multiplier':'With lower tiers',dollars(m.break_even))}</dl>
    <p>Break-even equals (price − credited lower return) × outcomes / expected share. Actual sales can change as the jackpot grows.</p>
    ${mm?'<p>The <a href="https://www.megamillions.com/How-to-Play.aspx" target="_blank" rel="noopener noreferrer">published multiplier odds</a> are rounded. We use their implied average for non-jackpot prizes.</p>':''}
  </details>
  ${custom?'<p class="scenario-note">Custom scenario · Draw lines stay the same.</p>':''}`;
}
function modelPanel(g){
  return `<section class="panel model">
    <div class="section-head"><h2>Payout model</h2><span class="small-label">ANNUITY · PRE-TAX</span></div>
    <div id="model-results" aria-live="polite">${returns(g,g.model)}</div>
    <details class="scenario">
      <summary>Change jackpot or sales</summary>
      <form id="scenario-form">
        <label>Jackpot ($)<input name="jackpot" type="number" min="0" max="999999999999" required step="1" value="${g.model?.jackpot??''}"></label>
        <label>Other tickets sold<input name="sales" type="number" min="0" max="999999999999" required step="1" value="${g.sales}"></label>
        <button type="submit">Calculate</button><button type="reset">Reset</button><output></output>
      </form>
    </details></section>`;
}
function oddsPanel(g){
  return `<section class="panel">
    <div class="section-head"><h2>Odds per line</h2><span class="small-label">FAIR DRAW</span></div>
    <dl>${label('Jackpot','1 in '+format(g.outcomes))}${label('Any prize','1 in '+g.any_one_in.toFixed(2))}</dl>
    <details class="tiers"><summary>All nine prize tiers</summary>
    <p>Choose 5 of ${g.main}, then 1 of ${g.bonus}. There are ${format(g.main_sets)} possible main sets. Each has ${g.bonus} possible bonus balls.</p>
    <div class="table-scroll"><table><thead><tr><th>Match</th><th>Outcomes</th><th>Odds, 1 in</th><th>Base</th></tr></thead>
    <tbody>${g.tiers.map((t,i)=>`<tr><th scope="row">${t.matches}${t.bonus?' + B':''}</th><td>${format(t.count)}</td>
      <td>${format(Math.round(t.one_in))}</td><td>${i===0?'Jackpot':t.base?dollars(t.base):'Varies'}</td></tr>`).join('')}</tbody></table></div>
    <p>B means the ${g.label}. Outcome counts are exact. Tier odds round to the nearest whole number. ${g.id==='superlotto-plus'?'All prizes vary with sales and winners.':'Base prizes use national examples. California payouts vary with sales and winners.'}</p>
    <p>For k matching mains, count C(5, k) × C(${g.main-5}, 5 − k). Multiply by ${g.bonus-1} if the bonus misses. The nine winning tiers cover ${format(g.winning_outcomes)} outcomes.</p>
    <p>A fair draw has log₂(${format(g.outcomes)}) = ${g.entropy.toFixed(4)} bits of entropy.</p></details></section>`;
}
function methodPanel(g){
  const w=g.wheel;
  let body;
  if(g.id==='mega-millions'){
    body=`<p>Search ${format(g.candidates)} sets from 32–70. Neighbours must be at least two apart, and the largest number must exceed the smallest by at least 30.</p>
      <p>Each round adds five new groups of four. Among eligible lines, take the least total overlap with earlier lines, breaking ties in numerical order. Ten lines can cover at most ${g.covered_fours} such groups.</p>
      <p>For line i, starting at zero, the Mega Ball is 13 + ((7i + 5) mod 12). The draw date and previous result have no effect.</p>
      <p>The entire high field contains ${format(g.high_sets)} of ${format(g.main_sets)} main sets. The independent prize multiplier applies only to lower tiers.</p>`;
  }else if(g.id==='powerball'){
    body=`<p>Start at the Pacific draw date as an integer (${g.start_index}). Increment k by one per candidate. The sequence repeats every ${format(g.period)} steps.</p>
      <p>Sort the five values 1 + ((k × a + b) mod 69) using a = (17, 29, 41, 53, 61) and b = (3, 11, 7, 19, 13). The Powerball is 1 + ((11k + 5) mod 26).</p>
      <ol><li>Require five different mains.</li><li>At least three must be 32 or higher.</li>
        <li>Exclude five equally spaced mains.</li><li>Keep sums from 120 through 240.</li>
        <li>Require a Powerball of 14 or higher.</li><li>Exclude the exact previous winning line.</li>
        <li>Exclude complete lines already accepted.</li></ol>
      <p>The 26-ball pool makes the outcome count 169/168 of the 70/24 game. On the national schedule, adding the Powerball to four matches multiplies that prize by ${g.four_prize_ratio}.</p>`;
  }else{
    body=`<p>Count down from 47 to 32, skipping multiples of five. Take the first ten numbers and sort them. The pool stays the same across draws.</p>
      <p>From ${w.pool_sets} possible rows, repeatedly take the one covering the most new four-number groups. Break ties in numerical order. All ${g.covered_fours} groups are covered in ${g.lines.length} lines. The Schönheim lower bound is ${w.four_subset_bound}.</p>
      <p>Starting at i = 0, attach Mega Number 14 + (i mod 14) in wheel order. The pool condition covers ${w.pool_sets} of ${format(g.main_sets)} possible main sets.</p>
      <p>This game has fewer than one seventh as many outcomes as either multi-state game. Each of its nine prizes uses a separate shared pool. Change the sales assumption to see how the expected shares change.</p>`;
  }
  return `<section class="panel rationale">
    <h2>${g.algorithm}</h2>
    <p>${g.previous?`Previous result · ${shortDate(g.previous_date)}<br><strong>${g.previous.slice(0,5).join(' · ')} + ${g.previous[5]}</strong>`:'Previous result pending.'}</p>
    <p>${g.source==='calottery'?'California Lottery · date checked':g.source==='document'?'Dec 28, 2026 study snapshot':'California Lottery · update pending'}</p>
    <details class="method"><summary>How the lines are selected</summary>
      ${body}
      <p>In an independent fair draw each distinct line covers one outcome. Duplicates add no coverage. Past draws give no predictive advantage. How popular these numbers are with other players is unknown.</p>
    </details></section>`;
}
function renderGame(){
  const g=choices();
  el('lottery-detail').hidden=false;
  el('lottery-detail').dataset.game=g.id;
  renderLines();
  el('lottery-analysis').innerHTML=oddsPanel(g)+modelPanel(g)+methodPanel(g);
}

async function calculate(form){
  const g=choices(),button=form.querySelector('[type=submit]'),error=form.querySelector('output');
  const params=new URLSearchParams({game:g.id,jackpot:form.elements.jackpot.valueAsNumber,
    sales:form.elements.sales.valueAsNumber});
  error.textContent='';
  button.disabled=true;
  try{
    const response=await fetch('/api/lottery/model?'+params,{signal:AbortSignal.timeout(6000)});
    if(!response.ok)throw Error();
    const model=await response.json();
    if(form.isConnected)el('model-results').innerHTML=returns(g,model,true);
  }catch{error.textContent='Calculation unavailable. Try again.';}
  finally{button.disabled=false;}
}
function announce(message){
  el('lottery-message').textContent=message;
  el('lottery-message').hidden=!message;
}
function draw(data){
  const old=report,prior=old&&choices();
  report=data;
  if(!example)upcoming=data;
  if(!loaded){load();loaded=true;}
  if(!selected)selected=report.games.reduce((a,b)=>b.date<a.date||b.date===a.date&&b.draw<a.draw?b:a).id;
  el('lottery-time').textContent=example?'DEC 2026':clock(report.minute)+' PT';
  announce(example?'Study snapshot from December 28, 2026. Draw results and jackpot estimates are fixed for reproducibility.':'');
  if(!old||JSON.stringify(old.games)!==JSON.stringify(report.games)){
    gameCards();
    if(!prior||JSON.stringify(prior)!==JSON.stringify(choices()))renderGame();
    if(!old||old.games.some((g,i)=>g.date!==report.games[i].date))renderSaved();
  }
}
async function refresh(first=false){
  clearTimeout(timer);
  request?.abort();
  const controller=request=new AbortController();
  const timeout=setTimeout(()=>controller.abort(),8000);
  try{
    const response=await fetch('/api/lottery'+(example?'/example':''),{cache:'no-store',signal:controller.signal});
    if(!response.ok)throw Error();
    const data=await response.json();
    if(data.revision!=='per-game-v2'||data.games?.length!==3)throw Error();
    if(request===controller)draw(data);
  }catch{
    if(request===controller)announce(report?'Update failed. The last displayed draw may be stale. Retrying automatically.':'Draw data unavailable. Retrying automatically.');
  }finally{
    clearTimeout(timeout);
    if(request===controller&&visible&&(!example||!report)){
      const wait=first&&report?.games.some(g=>g.source!=='calottery')?3000:15000;
      timer=setTimeout(refresh,wait);
    }
  }
}
el('lottery-mode').onclick=e=>{
  const button=e.target.closest('[data-window]');
  if(!button||button.getAttribute('aria-pressed')==='true')return;
  example=button.dataset.window==='example';
  for(const b of el('lottery-mode').children)b.setAttribute('aria-pressed',String(b===button));
  report=null;
  el('lottery-games').replaceChildren();
  el('lottery-detail').hidden=true;
  el('saved-picks').replaceChildren();
  announce('Loading draw information…');
  refresh(true);
};
el('lottery-games').onclick=e=>{
  const target=e.target.closest('button');
  if(!target||target.id===selected)return;
  selected=target.id;
  view='picks';
  for(const card of el('lottery-games').children)card.setAttribute('aria-pressed',String(card===target));
  renderGame();
};
el('lottery-lines').onclick=e=>{
  const b=e.target.closest('button');
  if(!b)return;
  if(b.dataset.view){
    view=b.dataset.view;
    renderLines();
    el('lottery-lines').querySelector(`[data-view="${view}"]`).focus({preventScroll:true});
  }else if(b.id==='save-set')save();
  else if(b.dataset.save!==undefined)save(Number(b.dataset.save));
};
el('lottery-analysis').onsubmit=e=>{e.preventDefault();calculate(e.target);};
el('lottery-analysis').onreset=e=>{
  if(e.target.querySelector('[type=submit]').disabled){e.preventDefault();return;}
  const g=choices();
  el('model-results').innerHTML=returns(g,g.model);
  e.target.querySelector('output').textContent='';
};
el('saved-picks').onsubmit=e=>{
  e.preventDefault();
  compare(e.target,saved[Number(e.target.closest('.saved-row').querySelector('[data-remove]').dataset.remove)]);
};
el('saved-picks').oninput=e=>{e.target.form.querySelector('output').textContent='';};
el('saved-picks').onclick=e=>{
  const button=e.target.closest('[data-remove]');
  if(button){saved.splice(Number(button.dataset.remove),1);persist();}
};
window.addEventListener('storage',e=>{
  if(e.key===storageKey||e.key===null){
    if(report){load();renderSaved();saveState();}
    else loaded=false;
  }
});
export function setVisible(show){
  visible=show;
  clearTimeout(timer);
  request?.abort();
  request=null;
  if(show)refresh(true);
}
