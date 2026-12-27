const {chromium}=require('playwright');
const assert=require('node:assert/strict');
const path=require('node:path');

(async()=>{
  const browser=await chromium.launch({headless:true,args:['--no-sandbox']});
  try{
    const page=await browser.newPage({viewport:{width:1440,height:1050},timezoneId:'Asia/Tokyo'});
    const errors=[],requests=[];
    page.on('pageerror',e=>errors.push(e.message));
    page.on('request',r=>requests.push(new URL(r.url()).pathname));
    // Without a deployment URL, run entirely from the local dashboard files.
    if(!process.env.NOVA_URL)await page.route('**/*',route=>{
      const file=new URL(route.request().url()).pathname.slice(1)||'index.html';
      if(!['index.html','style.css','app.js','lottery.js','lottery/math.mjs',
          'lottery/powerball.mjs','lottery/mega-millions.mjs','lottery/superlotto-plus.mjs'].includes(file))return route.abort();
      return route.fulfill({path:path.join(__dirname,'../dashboard',file)});
    });
    const at=iso=>page.clock.setFixedTime(new Date(iso));
    await at('2026-12-28T02:59:00Z'); // Sunday at 6:59 PM Pacific
    await page.goto(process.env.NOVA_URL||'http://localhost/');
    assert.ok(!requests.some(p=>p.startsWith('/lottery')));
    const ready=()=>page.locator('#new-all:enabled').waitFor({timeout:5000});
    const dates=()=>page.locator('.draw-date').allTextContents();
    const rows=()=>page.locator('#lottery-games .balls').evaluateAll(lines=>lines.map(line=>[...line.children].map(n=>Number(n.textContent))));
    const check=lines=>{
      assert.equal(lines.length,3);
      lines.forEach((line,i)=>{
        const [max,bonus]=[[69,26],[70,24],[47,27]][i];
        assert.equal(line.length,6);
        assert.ok(line.slice(0,5).every((n,j)=>Number.isInteger(n)&&n>0&&n<=max&&(!j||n>line[j-1])));
        assert.ok(Number.isInteger(line[5])&&line[5]>0&&line[5]<=bonus);
      });
    };
    await page.locator('#crypto-tab').press('End');
    await ready();
    assert.equal(await page.locator('#lottery-tab').getAttribute('aria-selected'),'true');
    assert.equal(await page.locator('#market-panel').isVisible(),false);
    assert.deepEqual(await dates(),['Mon, Dec 28, 2026','Tue, Dec 29, 2026','Wed, Dec 30, 2026']);
    const first=await rows();check(first);
    assert.deepEqual(first,[[23,37,42,58,64,6],[11,13,47,48,63,15],[10,35,42,43,46,11]]);
    assert.deepEqual(await page.locator('.pattern-chance').allTextContents(),['13.10%','0.88%','4.69%']);
    const titles=['Hypergeometric model','Dynamic programming','Order statistics'];
    const checkDrawPicks=async()=>{
      const lines=await rows();
      check(lines);
      assert.deepEqual(await page.locator('.pick-method strong').allTextContents(),titles);
      const explanations=await page.locator('.pick-reason').allTextContents();
      const values=await page.locator('.pattern-value').allTextContents();
      const odds=await page.locator('.game-info span').allTextContents();
      const bands=[0,0,0];
      for(const n of lines[0].slice(0,5))bands[Math.floor((n-1)/23)]++;
      const sum=lines[1].slice(0,5).reduce((a,b)=>a+b);
      assert.equal(values[0],bands.join(' · '));
      assert.deepEqual(bands.sort(),[1,2,2]);
      assert.equal(values[1],String(sum));
      assert.ok(sum>=147&&sum<=208);
      assert.equal(values[2],'36');
      assert.equal(lines[2][4]-lines[2][0],36);
      assert.match(explanations[0],/1,472,207/);
      assert.match(explanations[1],/147–208 \(50.90%\)/);
      assert.match(explanations[2],/71,995/);
      explanations.forEach((explanation,i)=>{
        assert.ok(explanation.includes(['32.16%','31.75%','44.54%'][i]));
        assert.ok(odds[i].includes(['292,201,338','290,472,336','41,416,353'][i]));
      });
    };
    await checkDrawPicks();
    await page.locator('#powerball summary').click();
    assert.ok(await page.locator('#powerball .selection').isVisible());
    await page.locator('#powerball .save-pick').click();
    assert.ok(await page.locator('#powerball .save-pick').isDisabled());
    const saved=await page.locator('.saved-row .balls').textContent();
    await page.screenshot({path:'/tmp/nova-lottery-desktop.png',fullPage:true});
    await page.locator('#powerball .new-pick').click();
    assert.deepEqual((await rows()).slice(1),first.slice(1));
    assert.match(await page.locator('#powerball .selection').textContent(),/at random/);
    await page.locator('#powerball .restore-pick').click();
    assert.deepEqual(await rows(),first);
    assert.ok(await page.locator('#powerball .save-pick').isDisabled());
    for(let i=0;i<50;i++){
      await page.evaluate(()=>document.getElementById('new-all').click());
      check(await rows());
    }
    const refreshed=await rows();
    assert.deepEqual(await page.locator('.pick-method strong').allTextContents(),Array(3).fill('Random pick'));
    assert.equal(await page.locator('.pattern-value').nth(1).textContent(),String(refreshed[1].slice(0,5).reduce((a,b)=>a+b)));
    assert.equal(await page.locator('.pattern-value').nth(2).textContent(),String(refreshed[2][4]-refreshed[2][0]));
    await page.locator('#lottery-tab').press('ArrowRight');
    assert.ok(await page.locator('#market-panel').isVisible());
    await page.locator('#crypto-tab').press('ArrowLeft');
    await page.waitForTimeout(1800);
    assert.deepEqual(await rows(),refreshed);
    assert.ok(page.url().endsWith('#lottery'));
    await page.reload();
    await ready();
    assert.ok(await page.locator('#lottery-panel').isVisible());
    assert.equal(await page.locator('#trading-status').isVisible(),false);
    assert.equal(await page.locator('.saved-row .balls').textContent(),saved);
    assert.match(await page.locator('.saved-row').textContent(),/Hypergeometric model/);
    assert.deepEqual(await rows(),first);
    await page.locator('.pick-reason').evaluateAll(list=>list.forEach(d=>d.open=true));
    await page.screenshot({path:'/tmp/nova-lottery-models.png',fullPage:true});
    for(const width of [1024,768,390,320]){
      await page.setViewportSize({width,height:845});
      assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth>innerWidth),false);
      assert.ok(await page.locator('#lottery-games article').evaluateAll(cards=>cards.every(c=>c.scrollWidth<=c.clientWidth)));
      if(width===390)await page.screenshot({path:'/tmp/nova-lottery-mobile.png',fullPage:true});
    }
    await page.locator('#mega-millions .save-pick').click();
    await page.locator('#superlotto-plus .save-pick').click();
    assert.equal(await page.locator('.check-result:visible').count(),0);
    // Pacific cutoffs and rolls, including New Year and daylight saving time.
    for(const [id,close,draw,next] of [
      ['powerball','2026-12-29T03:00Z','2026-12-29T03:59Z','Wed, Dec 30, 2026'],
      ['mega-millions','2026-12-30T03:45Z','2026-12-30T04:00Z','Fri, Jan 1, 2027'],
      ['superlotto-plus','2026-12-31T03:45Z','2026-12-31T03:57Z','Sat, Jan 2, 2027'],
      ['powerball','2027-06-08T02:00Z','2027-06-08T02:59Z','Wed, Jun 9, 2027']
    ]){
      await at(close);
      await page.locator(`#${id} .entry-time`).filter({hasText:'Entries closed'}).waitFor({timeout:3000});
      await at(draw);
      await page.locator(`#${id} .draw-date`).filter({hasText:next}).waitFor({timeout:3000});
      await checkDrawPicks();
    }
    const pb=page.locator('.saved-row[data-game="powerball"]');
    assert.equal(await pb.locator('.balls').textContent(),saved);
    await pb.locator('summary').click();
    for(const [input,expected] of [
      ['1 1 2 3 4 5',/five different/],['1 2 3 4 5 27',/1–26/],
      ['6 37 42 9 7 6',/2 of 5 main numbers matched · Powerball matched\nBand counts · Pick 1 · 2 · 2 \/ Draw 3 · 2 · 0/],
      ['64,58,42,37,23,4',/5 of 5 main numbers matched · Powerball missed/],
      [first[0].join(' '),/5 of 5 main numbers matched · Powerball matched/]
    ]){
      await pb.locator('input').fill(input);
      await pb.locator('form button').click();
      assert.match(await pb.locator('output').textContent(),expected);
    }
    for(const [id,expected] of [
      ['mega-millions',/Five-ball sum · Pick 182 \/ Draw 15/],
      ['superlotto-plus',/High − low · Pick 36 \/ Draw 4/]
    ]){
      const row=page.locator(`.saved-row[data-game="${id}"]`);
      await row.locator('summary').click();
      await row.locator('input').fill('1 2 3 4 5 24');
      await row.locator('form button').click();
      assert.match(await row.locator('output').textContent(),expected);
    }
    assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth>innerWidth),false);
    for(let i=0;i<3;i++)await page.locator('[data-remove]').first().click();
    assert.equal(await page.locator('.saved-row').count(),0);
    await page.evaluate(()=>localStorage.setItem('nova.lottery.saved.v1',JSON.stringify([
      {id:'powerball',date:'2026-12-28',numbers:[21,28,43,47,66],bonus:3,method:'balanced'},
      {id:'mega-millions',date:'2026-12-29',numbers:[1,2,3,4,5],bonus:24}
    ])));
    await page.reload();
    await ready();
    assert.match(await page.locator('.saved-row').first().textContent(),/Earlier balanced pick/);
    assert.match(await page.locator('.saved-row').last().textContent(),/Random pick/);
    assert.deepEqual(errors,[]);
    console.log('Lottery passed: independent models, reasoning, odds, random picks, saved methods, match checks, tabs, responsive layout and Pacific rollover');
  }finally{await browser.close();}
})().catch(e=>{console.error(e);process.exit(1);});
