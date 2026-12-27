import powerball from './lottery/powerball.mjs';
import megaMillions from './lottery/mega-millions.mjs';
import superLotto from './lottery/superlotto-plus.mjs';
import {choose,drawPick} from './lottery/math.mjs';

const games=[powerball,megaMillions,superLotto];
const format=n=>n.toLocaleString('en-US');
const combinations=n=>choose(n,5);
const el=id=>document.getElementById(id);
const pacific=new Intl.DateTimeFormat('en-US',{timeZone:'America/Los_Angeles',year:'numeric',
  month:'2-digit',day:'2-digit',hour:'2-digit',minute:'2-digit',hourCycle:'h23'});
const dateLabel=new Intl.DateTimeFormat('en-US',{timeZone:'UTC',weekday:'short',month:'short',day:'numeric',year:'numeric'});
const pad=n=>String(n).padStart(2,'0');
const clock=m=>`${Math.floor(m/60)%12||12}:${pad(m%60)} ${m<720?'AM':'PM'}`;
function california(now){
  const parts=Object.fromEntries(pacific.formatToParts(now).map(p=>[p.type,Number(p.value)]));
  // Use UTC only for calendar arithmetic on the California civil date.
  return {date:Date.UTC(parts.year,parts.month-1,parts.day),minutes:parts.hour*60+parts.minute};
}
function upcoming(game,local){
  const day=new Date(local.date);
  if(local.minutes>=game.draw)day.setUTCDate(day.getUTCDate()+1);
  while(!game.days.includes(day.getUTCDay()))day.setUTCDate(day.getUTCDate()+1);
  return {date:day.toISOString().slice(0,10),closed:day.getTime()===local.date&&local.minutes>=game.close};
}
function ball(max){
  // Discard the incomplete interval so all ball numbers are equally likely.
  const sample=new Uint8Array(1);
  do{crypto.getRandomValues(sample);}while(sample[0]>=256-256%max);
  return 1+sample[0]%max;
}
function randomPick(game,date){
  const numbers=new Set();
  while(numbers.size<5)numbers.add(ball(game.main));
  return {id:game.id,date,numbers:[...numbers].sort((a,b)=>a-b),bonus:ball(game.bonus),method:'random'};
}
function methodName(g,p){
  if(p.method===g.method)return g.title;
  if(p.method==='balanced')return 'Earlier balanced pick';
  return 'Random pick';
}
function valid(p){
  const game=games.find(g=>g.id===p?.id);
  return game&&typeof p.date==='string'&&/^\d{4}-\d{2}-\d{2}$/.test(p.date)&&Number.isFinite(Date.parse(p.date))&&
    Array.isArray(p.numbers)&&p.numbers.length===5&&p.numbers.every((n,i)=>Number.isInteger(n)&&n>=1&&n<=game.main&&(!i||n>p.numbers[i-1]))&&
    Number.isInteger(p.bonus)&&p.bonus>=1&&p.bonus<=game.bonus;
}
const same=(a,b)=>a.id===b.id&&a.date===b.date&&a.bonus===b.bonus&&a.numbers.join()===b.numbers.join();
const storageKey='nova.lottery.saved.v1';
const current=new Map();
let saved=[],timer;
function temporary(){
  el('lottery-storage').textContent='Browser storage unavailable. Changes last only on this page.';
}
function load(){
  try{
    const data=JSON.parse(localStorage.getItem(storageKey)||'[]');
    saved=Array.isArray(data)?data.filter(valid):[];
  }catch{temporary();}
}
function persist(){
  try{localStorage.setItem(storageKey,JSON.stringify(saved));}catch{temporary();}
  renderSaved();
  update();
}
function balls(game,p){
  return p.numbers.map(n=>`<span>${pad(n)}</span>`).join('')+
    `<span class="special" aria-label="${game.label} ${p.bonus}">${pad(p.bonus)}</span>`;
}
function compare(form,p){
  const g=games.find(game=>game.id===p.id);
  const parts=form.elements.result.value.trim().split(/[\s,]+/);
  const numbers=parts.slice(0,5).map(Number).sort((a,b)=>a-b);
  const bonus=Number(parts[5]);
  const output=form.querySelector('output');
  if(parts.length!==6||!parts.every(n=>/^\d{1,2}$/.test(n))||!valid({id:g.id,date:p.date,numbers,bonus})){
    output.textContent=`Enter five different numbers from 1–${g.main}, then the ${g.label} from 1–${g.bonus}.`;
    return;
  }
  const matches=numbers.filter(n=>p.numbers.includes(n)).length;
  output.textContent=`${matches} of 5 main numbers matched · ${g.label} ${p.bonus===bonus?'matched':'missed'}`;
  if(p.method===g.method){
    output.textContent+=`\n${g.stat} · Pick ${g.profile(p.numbers).value} / Draw ${g.profile(numbers).value}`;
  }
}
function renderSaved(){
  el('saved-count').textContent=`${saved.length} SAVED`;
  el('saved-picks').innerHTML=saved.map((p,i)=>{
    const g=games.find(game=>game.id===p.id);
    return `<div class="saved-row" data-game="${g.id}">
      <div><strong>${g.name}</strong><p>${dateLabel.format(Date.parse(p.date))}</p>
        <p>${methodName(g,p)}</p></div>
      <div class="balls">${balls(g,p)}</div>
      <button type="button" data-remove="${i}" aria-label="Remove ${g.name} pick ${i+1}">Remove</button>
      <details class="check-result" hidden>
        <summary>Check against official numbers</summary>
        <form>
          <label>Enter the five main numbers, then the ${g.label}. Separate them with spaces or commas.
            <input name="result" autocomplete="off" required maxlength="48">
          </label>
          <button type="submit">Check pick</button>
          <output></output>
        </form>
      </details>
    </div>`;
  }).join('')||'<div class="empty">Select Save pick to keep a set of numbers here.</div>';
}
function showReasoning(article,g,p){
  const modeled=p.method===g.method;
  const profile=g.profile(p.numbers);
  const total=combinations(g.main);
  const percentage=100*profile.ways/total;
  article.querySelector('.pick-method strong').textContent=methodName(g,p);
  article.querySelector('.restore-pick').hidden=modeled;
  article.querySelector('.pattern-value').textContent=profile.value;
  article.querySelector('.pattern-chance').textContent=percentage.toFixed(percentage<0.01?6:2)+'%';
  article.querySelector('.selection').textContent=modeled?g.reasoning:
    'Your browser chose this line at random. The calculation below describes the resulting pattern.';
  article.querySelector('.pattern-detail').textContent=profile.detail;
  article.querySelector('.pattern-formula').textContent=
    (profile.recurrence?profile.recurrence+'\n':'')+profile.formula+' = '+format(profile.ways);
  article.querySelector('.pattern-count').textContent=
    `This pattern covers ${format(profile.ways)} of ${format(total)} sets. Each individual set has the same chance.`;
}
function card(g){
  const article=document.createElement('article');
  article.id=g.id;
  article.dataset.game=g.id;
  const days=g.days.map(n=>['Sun','Mon','Tue','Wed','Thu','Fri','Sat'][n]).join(' · ');
  const odds=combinations(g.main)*g.bonus;
  // There are C(main - 5, 5) possible draws that miss every number on the line.
  const anyMain=100*(1-combinations(g.main-5)/combinations(g.main));
  article.innerHTML=`<div class="game-title"><h3>${g.name}</h3><span>$${g.price} / play</span></div>
    <p>${days} · ${clock(g.draw)} PT</p>
    <div class="lottery-draw"><div class="small-label">NEXT DRAW</div>
      <strong class="draw-date"></strong><p class="entry-time"></p></div>
    <div class="balls" aria-live="polite" aria-atomic="true"></div>
    <div class="ranges">5 numbers · 1–${g.main} <span>${g.label} · 1–${g.bonus}</span></div>
    <div class="pick-method"><strong></strong><button type="button" class="restore-pick" hidden>Show draw pick</button></div>
    <dl class="pattern-stats">
      <div><dt>${g.stat}</dt><dd class="pattern-value"></dd></div>
      <div><dt>${g.event} in a draw</dt><dd class="pattern-chance"></dd></div>
    </dl>
    <details class="pick-reason"><summary>Why these numbers?</summary>
      <p class="selection"></p>
      <p class="pattern-detail"></p>
      <code class="pattern-formula"></code>
      <p class="pattern-count"></p>
      <p>The ${g.label} is selected separately. Any line has a 1 in ${g.bonus} chance of matching it and a ${anyMain.toFixed(2)}% chance of matching at least one main number. One main match alone pays no prize.</p>
    </details>
    <div class="lottery-actions"><button type="button" class="new-pick">Random pick</button>
      <button type="button" class="save-pick">Save pick</button></div>
    <div class="game-info"><span>Jackpot odds · 1 in ${format(odds)}</span>
      <a href="https://www.calottery.com/en/draw-games/${g.id}" target="_blank" rel="noopener noreferrer">Official results ↗</a></div>`;
  article.querySelector('.new-pick').onclick=()=>update(Date.now(),[g]);
  article.querySelector('.restore-pick').onclick=()=>{current.delete(g.id);update();};
  article.querySelector('.save-pick').onclick=()=>{
    const p=current.get(g.id);
    if(!saved.some(s=>same(s,p))){saved.unshift(p);persist();}
  };
  el('lottery-games').append(article);
}
function update(now=Date.now(),randomize=[]){
  const local=california(now);
  el('lottery-time').textContent=clock(local.minutes)+' PT';
  for(const g of games){
    const article=el(g.id),draw=upcoming(g,local);
    if(randomize.includes(g)||current.get(g.id)?.date!==draw.date){
      const p=randomize.includes(g)?randomPick(g,draw.date):drawPick(g,draw.date);
      current.set(g.id,p);
      article.querySelector('.draw-date').textContent=dateLabel.format(Date.parse(p.date));
      article.querySelector('.balls').innerHTML=balls(g,p);
      showReasoning(article,g,p);
    }
    article.querySelector('.entry-time').textContent=draw.closed?'Entries closed for this draw':`Entry closes at ${clock(g.close)} PT on draw day`;
    const save=article.querySelector('.save-pick');
    save.disabled=saved.some(s=>same(s,current.get(g.id)));
    save.textContent=save.disabled?'Saved ✓':'Save pick';
  }
  el('saved-picks').querySelectorAll('.check-result').forEach((details,i)=>{
    const p=saved[i];
    details.hidden=p.date>=current.get(p.id).date;
  });
}
export function setVisible(visible){
  clearInterval(timer);
  if(!visible)return;
  if(!el('lottery-games').childElementCount){
    load();
    games.forEach(card);
    renderSaved();
    el('new-all').disabled=false;
    el('new-all').onclick=()=>update(Date.now(),games);
    el('saved-picks').onsubmit=e=>{
      e.preventDefault();
      const row=e.target.closest('.saved-row');
      compare(e.target,saved[Number(row.querySelector('[data-remove]').dataset.remove)]);
    };
    el('saved-picks').oninput=e=>{e.target.form.querySelector('output').textContent='';};
    el('saved-picks').onclick=e=>{
      const button=e.target.closest('[data-remove]');
      if(button){saved.splice(Number(button.dataset.remove),1);persist();}
    };
    window.addEventListener('storage',e=>{
      if(e.key===storageKey||e.key===null){load();renderSaved();update();}
    });
  }
  update();
  let minute=Math.floor(Date.now()/60000);
  timer=setInterval(()=>{
    const next=Math.floor(Date.now()/60000);
    if(next!==minute){minute=next;update();}
  },1000);
}
