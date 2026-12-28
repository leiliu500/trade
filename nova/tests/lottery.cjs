const {chromium}=require('playwright');
const assert=require('node:assert/strict');
const path=require('node:path');
const {execFileSync}=require('node:child_process');

const cli=(...args)=>JSON.parse(execFileSync(path.resolve(__dirname,'../../build/nova-lottery'),args));
const live=process.env.NOVA_URL;
const reference=cli('--example');
let current=reference;

(async()=>{
  const browser=await chromium.launch({executablePath:process.env.CHROMIUM_PATH,headless:true,args:['--no-sandbox']});
  try{
    const page=await browser.newPage({viewport:{width:1440,height:1050},timezoneId:'Asia/Tokyo'});
    const errors=[],requests=[];
    page.setDefaultTimeout(6000);
    page.on('pageerror',e=>errors.push(e.message));
    page.on('request',r=>requests.push(new URL(r.url()).pathname));
    // Offline checks use the actual compiled C engine for every response.
    if(!live)await page.route('**/*',route=>{
      const url=new URL(route.request().url()),file=url.pathname.slice(1)||'index.html';
      if(file==='api/lottery')return current?route.fulfill({json:current}):route.fulfill({status:503});
      if(file==='api/lottery/example')return route.fulfill({json:reference});
      if(file==='api/lottery/model'){
        const args=['game','jackpot','sales'].map(key=>url.searchParams.get(key));
        return route.fulfill({json:cli('--model',...args)});
      }
      if(!['index.html','style.css','app.js','lottery.js'].includes(file))return route.abort();
      return route.fulfill({path:path.join(__dirname,'../dashboard',file)});
    });
    const ready=()=>page.locator('#lottery-games button').last().waitFor();
    const rows=()=>page.locator('.line-list .balls').evaluateAll(lines=>lines.map(line=>
      [...line.children].map(n=>Number(n.textContent))));
    const stored=()=>page.evaluate(()=>JSON.parse(localStorage.getItem('nova.lottery.saved.v1')));
    const width=async width=>{
      await page.setViewportSize({width,height:850});
      const over=await page.evaluate(()=>[document.documentElement,...document.querySelectorAll(
        '#lottery-games button,#lottery-panel .panel,.balls,.line-list li,.play-stats,.wheel-list')]
        .filter(c=>c.scrollWidth>c.clientWidth+1).map(c=>[c.id||c.className,c.clientWidth,c.scrollWidth]));
      assert.deepEqual(over,[],`Overflow at ${width}px: ${JSON.stringify(over)}`);
    };
    await page.goto(live||'http://localhost/');
    assert.ok(!requests.some(p=>p.includes('lottery')));
    await page.locator('#crypto-tab').press('End');
    await ready();
    assert.equal(await page.locator('#lottery-tab').getAttribute('aria-selected'),'true');
    assert.equal(await page.locator('#market-panel').isVisible(),false);
    assert.equal(await page.locator('#lottery-games button').count(),3);
    await page.locator('[data-window=example]').click();
    await ready();
    await page.locator('#save-set').waitFor();
    for(const g of reference.games){
      await page.locator('#'+g.id).click();
      assert.deepEqual(await rows(),g.lines);
      assert.ok((await page.locator('.play-stats').textContent()).includes(g.algorithm));
      assert.equal(await page.locator('#save-set').textContent(),`Save all ${g.lines.length}`);
      assert.ok((await page.locator('.play-stats').textContent()).includes('$'+g.set_cost));
      assert.equal(await page.locator('.tiers tbody tr').count(),9);
      assert.ok((await page.locator('#lottery-analysis').textContent()).includes(g.outcomes.toLocaleString('en-US')));
      assert.ok((await page.locator('.return-grid').textContent()).includes(g.model.expected_return.toFixed(2)));
      await page.locator('#lottery-analysis details').evaluateAll(list=>list.forEach(d=>d.open=true));
      if(g.id==='mega-millions'){
        assert.match(await page.locator('.method').textContent(),/145,002/);
        assert.match(await page.locator('.model-math').textContent(),/2.994–3.018/);
      }
      if(g.id==='powerball'){
        assert.equal(await page.locator('.method li').count(),7);
        assert.deepEqual(await page.locator('.sequence-index').allTextContents(),g.indices.map(k=>'k '+k));
      }
      if(g.id==='superlotto-plus'){
        assert.equal(await page.locator('[data-view=wheel]').count(),0);
        assert.equal(await page.locator('.pool-shares tbody tr').count(),9);
        assert.match(await page.locator('.pool-shares tbody').textContent(),/1\.8833/);
        assert.deepEqual((await rows()).map(a=>a.slice(0,5)),g.wheel.lines);
        assert.match(await page.locator('.pool').textContent(),/36 · 37 · 38/);
      }else{
        await page.locator('[data-view=wheel]').click();
        assert.deepEqual(await page.locator('.wheel-list li').evaluateAll(list=>list.map(li=>
          li.textContent.match(/\d+/g).map(Number))),g.wheel.lines);
        assert.equal(await page.locator('#save-set').count(),0);
        await width(320);
        await page.locator('[data-view=picks]').click();
      }
      for(const size of [320,390,690,768,846,1024,1440])await width(size);
      await page.locator('[data-save="0"]').click();
      assert.ok(await page.locator('[data-save="0"]').isDisabled());
      await page.locator('#save-set').click();
      assert.ok(await page.locator('#save-set').isDisabled());
      assert.equal((await stored()).filter(p=>p.id===g.id&&p.method===g.method).length,g.lines.length);
      await page.locator('#scenario-form input[name=sales]').fill('0');
      await page.locator('#scenario-form input[name=jackpot]').fill(String(g.outcomes));
      await page.locator('#scenario-form button[type=submit]').click();
      await page.locator('.scenario-note').waitFor();
      assert.match(await page.locator('.model-math').textContent(),/\$1\.00000/);
      assert.deepEqual(await rows(),g.lines);
      if(g.id==='superlotto-plus'){
        assert.deepEqual(await page.locator('.pool-shares tbody td:last-child').allTextContents(),Array(9).fill('100%'));
      }
      await page.locator('#scenario-form button[type=reset]').click();
      assert.equal(await page.locator('.scenario-note').count(),0);
    }
    assert.equal((await stored()).length,73);
    await page.locator('#lottery-tab').press('ArrowRight');
    assert.ok(await page.locator('#market-panel').isVisible());
    await page.locator('#crypto-tab').press('ArrowLeft');
    await ready();
    assert.ok(page.url().endsWith('#lottery'));
    await page.reload();
    await ready();
    assert.equal(await page.locator('.saved-row').count(),73);
    await page.locator('[data-remove]').first().click();
    assert.equal((await stored()).length,72);
    if(!live){
      current=cli('--at',String(Date.parse('2026-12-29T03:00Z')/1000));
      await page.reload();
      await ready();
      await page.locator('#powerball').click();
      assert.match(await page.locator('.entry-time').textContent(),/Entries closed/);
      assert.deepEqual(await rows(),reference.games[1].lines);
      current=cli('--at',String(Date.parse('2026-12-29T03:59Z')/1000));
      await page.reload();
      await ready();
      await page.locator('#powerball').click();
      assert.match(await page.locator('.pending').textContent(),/Dec 28/);
      assert.equal((await rows()).length,0);
      assert.equal(await page.locator('.check-result:visible').count(),10);
      const pb=page.locator('.saved-row[data-game=powerball]').first();
      await pb.locator('summary').click();
      for(const [input,expected] of [['1 1 2 3 4 5',/five different/],['1 2 3 4 5 27',/1–26/],
        ['69 61 51 28 11 18',/5 of 5 main numbers matched · Powerball matched/],
        ['11,28,51,61,69,1',/Powerball missed · Prize pattern/],['1 2 3 4 5 4',/No prize pattern/]]){
        await pb.locator('input').fill(input);
        await pb.locator('form button').click();
        assert.match(await pb.locator('output').textContent(),expected);
      }
      await width(320);
      current=cli('--at',String(Date.parse('2027-01-03T14:00Z')/1000));
      await page.reload();
      await ready();
      for(const g of reference.games){
        await page.locator('#'+g.id).click();
        assert.deepEqual(await rows(),g.id==='powerball'?[]:g.lines);
      }
      await page.evaluate(()=>localStorage.setItem('nova.lottery.saved.v1',JSON.stringify([
        {id:'powerball',date:'2026-12-28',numbers:[21,28,43,47,66],bonus:3,method:'balanced'},
        {id:'mega-millions',date:'2026-12-29',numbers:[1,2,3,4,5],bonus:24,method:'sum-v1'},
        {id:'superlotto-plus',date:'2026-12-30',numbers:[1,2,3,4,5],bonus:14},
        {id:'powerball',date:'2026-12-28',numbers:[4,30,49,50,68],bonus:22,method:'splitmix64-v1'},
        {id:'bogus',date:'2026-12-28',numbers:[1,2,3,4,5],bonus:1}
      ])));
      await page.reload();
      await ready();
      assert.equal(await page.locator('.saved-row').count(),4);
      assert.match(await page.locator('.saved-row').first().textContent(),/Earlier balanced pick/);
      assert.match(await page.locator('.saved-row').nth(2).textContent(),/Random pick/);
      assert.match(await page.locator('.saved-row').last().textContent(),/Earlier SplitMix64/);
      current=null;
      await page.reload();
      await page.locator('#lottery-message').filter({hasText:'unavailable'}).waitFor();
      await page.locator('[data-window=example]').click();
      await ready();
      await page.locator('#save-set').waitFor();
    }
    assert.deepEqual(errors,[]);
    console.log('Lottery browser passed: C results, game switching, scenarios, wheels, saved sets, tab navigation and responsive layout');
  }finally{await browser.close();}
})().catch(e=>{console.error(e);process.exit(1);});
