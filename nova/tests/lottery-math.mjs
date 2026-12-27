import test from 'node:test';
import assert from 'node:assert/strict';
import {choose,drawPick} from '../dashboard/lottery/math.mjs';
import powerball from '../dashboard/lottery/powerball.mjs';
import mega from '../dashboard/lottery/mega-millions.mjs';
import superlotto from '../dashboard/lottery/superlotto-plus.mjs';

// Independently enumerate each main pool once. Only keep a count and one
// witness per category, so even the 12 million Mega Millions lines fit easily.
function enumerate(n,key){
  const counts=new Map();
  for(let a=1;a<=n-4;a++)
    for(let b=a+1;b<=n-3;b++)
      for(let c=b+1;c<=n-2;c++)
        for(let d=c+1;d<=n-1;d++)
          for(let e=d+1;e<=n;e++){
            const id=key(a,b,c,d,e);
            const bin=counts.get(id);
            if(bin)bin.count++;
            else counts.set(id,{count:1,witness:[a,b,c,d,e]});
          }
  return counts;
}

function verifyCounts(game,bins,expected){
  let total=0;
  for(const {count,witness} of bins.values()){
    assert.equal(game.profile(witness).ways,count);
    total+=count;
  }
  assert.equal(total,expected);
  assert.equal(choose(game.main,5),expected);
}

function checkLine(game,numbers){
  assert.equal(numbers.length,5);
  assert.ok(numbers.every((n,i)=>Number.isInteger(n)&&n>=1&&n<=game.main&&(!i||n>numbers[i-1])));
}

test('Powerball: all ordered band counts and tied modes match exhaustive enumeration',()=>{
  // Base 6 keeps the three counts in distinct digits, even if all five fall together.
  const band=n=>n<=23?1:n<=46?6:36;
  const bins=enumerate(69,(a,b,c,d,e)=>band(a)+band(b)+band(c)+band(d)+band(e));
  verifyCounts(powerball,bins,11238513);
  assert.equal(bins.size,21);
  const peak=Math.max(...Array.from(bins.values(),b=>b.count));
  assert.equal(peak,1472207);
  const modes=new Set();
  for(let tie=0;tie<3;tie++){
    let first=true;
    const line=powerball.select(size=>{
      if(!first)return size-1;
      first=false;
      assert.equal(size,3);
      return tie;
    });
    checkLine(powerball,line);
    assert.equal(powerball.profile(line).ways,peak);
    modes.add(powerball.profile(line).value);
  }
  assert.deepEqual(modes,new Set(['1 · 2 · 2','2 · 1 · 2','2 · 2 · 1']));
});

test('Mega Millions: every sum, symmetry, central interval and first/last rank of every included sum',()=>{
  const bins=enumerate(70,(a,b,c,d,e)=>a+b+c+d+e);
  verifyCounts(mega,bins,12103014);
  assert.equal(bins.size,326);
  for(const [s,{count}] of bins)assert.equal(count,bins.get(355-s).count);
  let rank=0;
  for(let s=147;s<=208;s++){
    const {count}=bins.get(s);
    for(const offset of [0,count-1]){
      const line=mega.select(size=>{
        assert.equal(size,6159946);
        return rank+offset;
      });
      checkLine(mega,line);
      assert.equal(line.reduce((a,b)=>a+b),s);
    }
    rank+=count;
  }
  assert.equal(rank,6159946);
  assert.ok(rank>=12103014/2);
  assert.ok(rank-2*bins.get(147).count<12103014/2);
});

test('SuperLotto Plus: every span and all endpoint / interior ranks yield distinct valid sets',()=>{
  const bins=enumerate(47,(a,b,c,d,e)=>e-a);
  verifyCounts(superlotto,bins,1533939);
  assert.equal(bins.size,43);
  assert.equal(bins.get(36).count,71995);
  for(const [span,{count}] of bins)if(span!==36)assert.ok(count<71995);
  const lines=new Set();
  for(let start=0;start<11;start++){
    for(let rank=0;rank<6545;rank++){
      const line=superlotto.select(size=>size===11?start:rank);
      checkLine(superlotto,line);
      assert.equal(line[4]-line[0],36);
      lines.add(line.join());
    }
  }
  assert.equal(lines.size,bins.get(36).count);
});

test('Game-specific schedules, reproducibility, ranges, independent bonus streams and jackpot denominators',()=>{
  for(const [g,odds] of [[powerball,292201338],[mega,290472336],[superlotto,41416353]]){
    assert.equal(choose(g.main,5)*g.bonus,odds);
    const bonuses=new Set();
    const otherSelector={...g,select:index=>[index(100)]};
    for(let t=Date.UTC(2026,0,1);t<Date.UTC(2051,0,1);t+=86400000){
      const day=new Date(t);
      if(!g.days.includes(day.getUTCDay()))continue;
      const date=day.toISOString().slice(0,10);
      const p=drawPick(g,date);
      assert.deepEqual(p,drawPick(g,date));
      assert.equal(p.method,g.method);
      checkLine(g,p.numbers);
      assert.ok(Number.isInteger(p.bonus)&&p.bonus>=1&&p.bonus<=g.bonus);
      assert.equal(p.bonus,drawPick(otherSelector,date).bonus);
      bonuses.add(p.bonus);
      if(g===powerball)assert.equal(g.profile(p.numbers).ways,1472207);
      if(g===mega){
        const sum=p.numbers.reduce((a,b)=>a+b);
        assert.ok(sum>=147&&sum<=208);
      }
      if(g===superlotto)assert.equal(p.numbers[4]-p.numbers[0],36);
    }
    assert.equal(bonuses.size,g.bonus);
  }
});
