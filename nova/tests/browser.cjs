const {chromium}=require('playwright');
const assert=require('node:assert/strict');
(async()=>{
  const browser=await chromium.launch({headless:true,args:['--no-sandbox']});
  const page=await browser.newPage({viewport:{width:1440,height:1100}}),errors=[];
  page.on('pageerror',e=>errors.push(e.message));
  page.on('console',m=>{if(m.type()==='error')errors.push(m.text());});
  await page.goto(process.env.NOVA_URL||'http://127.0.0.1:3001/');
  await page.waitForFunction(()=>document.querySelectorAll('#markets .market').length===3);
  assert.match(await page.locator('#market-description').textContent(),/Kraken perpetual futures/);
  assert.match(await page.locator('#markets').textContent(),/PF_XBTUSD/);
  assert.doesNotMatch(await page.locator('#notice').textContent(),/Alpaca crypto|Alpaca spot/);
  assert.equal(await page.locator('#agents .agent').count(),6);
  assert.match(await page.locator('#markets').textContent(),/Cost-scaled displacement/);
  assert.match(await page.locator('#agents').textContent(),/Strategy v3/);
  assert.equal(await page.locator('#agents .current-rule').count(),6);
  assert.match(await page.locator('#agents').textContent(),/Crypto 15-minute trend/);
  assert.match(await page.locator('#markets').textContent(),/Trend warmup|15m move/);
  await page.locator('#agents').screenshot({path:'/tmp/nova-crypto-rules.png'});
  await page.locator('details summary').first().click();
  await page.waitForTimeout(2000);
  assert.equal(await page.locator('details[open]').count(),1);
  await page.screenshot({path:'/tmp/nova-crypto-desktop.png',fullPage:true});
  await page.getByRole('tab',{name:'Options'}).click();
  await page.waitForFunction(()=>document.querySelectorAll('#markets .market').length===2);
  assert.equal(await page.locator('#agents .agent').count(),4);
  assert.match(await page.locator('#notice').textContent(),/INDICATIVE/);
  assert.match(await page.locator('#markets').textContent(),/Anchor reclaim/);
  assert.match(await page.locator('#markets').textContent(),/Range expansion/);
  const spy=page.locator('#markets .market').first();
  assert.match(await spy.textContent(),/20s signed R².*5s move \/ noise.*20s range position/);
  assert.equal(await spy.locator('.feature-grid strong').filter({hasText:'C17'}).count(),3);
  assert.equal(await spy.locator('.feature-grid span').filter({hasText:/^AI /}).count(),3);
  assert.match(await page.locator('#agents').textContent(),/SPY trend and reclaim/);
  assert.match(await page.locator('#agents').textContent(),/QQQ trend and breakout v3.2/);
  assert.match(await page.locator('#markets').textContent(),/180s move.*5s acceleration.*Failed breakout.*Range ≥ 2× cost/);
  assert.doesNotMatch(await page.locator('#markets').textContent(),/Cost-scaled displacement/);
  assert.equal(await page.locator('#agents .results .current-rule').count(),4);
  assert.equal(await page.locator('#agents .results .lifetime').count(),4);
  // Exercise zero closes, an open entry, and a profitable current rule with a lifetime loss.
  const displayed=await page.evaluate(()=>{
    const table=document.createElement('div');
    const rows=a=>{
      table.innerHTML=ruleResults(a);
      return [...table.querySelectorAll('tbody tr')].map(tr=>[...tr.cells].map(td=>td.textContent));
    };
    const a={entries:29,closed:28,wins:25,net:-24.9032,
      entry_rule_performance:{entry_rule:'QQQ sustained entry v3.1',history_complete:true,entries:24,closed:23,wins:22,net:66.8388},
      earlier_entry_rule_performance:{history_complete:true,entries:5,closed:5,wins:3,net:-91.742}};
    const split=rows(a);
    a.entry_rule_performance={history_complete:true,entries:1,closed:0,wins:0,net:0};
    const empty=rows(a)[0];
    a.entry_rule_performance.history_complete=false;
    return {split,empty,incomplete:rows(a)};
  });
  assert.deepEqual(displayed.split,[
    ['Current','22 / 23','95.7%','$66.84'],['Earlier','3 / 5','60%','-$91.74'],['Lifetime','25 / 28','89.3%','-$24.90']
  ]);
  assert.deepEqual(displayed.empty,['Current','0 closed','—','—']);
  assert.deepEqual(displayed.incomplete,[displayed.split[2]]);
  await page.locator('#agents').screenshot({path:'/tmp/nova-rule-totals.png'});
  await page.screenshot({path:'/tmp/nova-options-desktop.png',fullPage:true});
  await page.setViewportSize({width:390,height:844});
  await page.screenshot({path:'/tmp/nova-options-mobile.png',fullPage:true});
  assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth>window.innerWidth),false);
  assert.equal(await page.locator('.agent-group').evaluateAll(groups=>groups.some(g=>g.scrollWidth>g.clientWidth)),false);
  await page.getByRole('tab',{name:'Crypto'}).click();
  await page.screenshot({path:'/tmp/nova-crypto-mobile.png',fullPage:true});
  assert.equal(await page.locator('.agent-group').evaluateAll(groups=>groups.some(g=>g.scrollWidth>g.clientWidth)),false);
  assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth>window.innerWidth),false);
  await page.route('**/api/state',route=>route.abort());
  await page.waitForFunction(()=>document.querySelector('#connection').textContent==='Connection lost');
  assert.match(await page.locator('#notice').textContent(),/stale/);
  const unexpected=errors.filter(x=>!x.includes('ERR_FAILED')&&!x.includes('favicon'));
  console.log(JSON.stringify({tabs:'passed',desktop:'passed',mobileOverflow:false,detailsSurvivePolling:true,disconnectState:'passed',errors:unexpected}));
  await browser.close();assert.deepEqual(unexpected,[]);
})().catch(e=>{console.error(e);process.exit(1);});
