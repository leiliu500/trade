const assert=require('node:assert/strict');
const fs=require('node:fs/promises');
const {chromium}=require('playwright');
(async()=>{
  const browser=await chromium.launch({args:['--no-sandbox']});
  try{
    const page=await browser.newPage({viewport:{width:1320,height:930}});
    const errors=[];
    page.on('pageerror',e=>errors.push(e.message));
    const url=process.env.DESK_URL||'http://127.0.0.1:3001';
    await page.goto(url);
    await page.waitForSelector('#matrix .reading');
    assert.equal(await page.locator('.card').count(),2);
    assert.equal((await page.request.post(url+'/api/state')).status(),405);
    assert.equal((await page.request.get(url+'/healthz')).status(),200);
    assert.equal((await page.request.get(url+'/api/options')).status(),404);
    const state=await (await page.request.get(url+'/api/state')).json();
    assert.equal(state.strategy,'perpetual-flow-2');
    assert.equal('options_asof' in state,false);
    assert.equal(await page.locator('#matrix .signal-row').count(),6);
    assert.equal(await page.locator('#matrix .reading').count(),10);
    assert.equal(await page.locator('#matrix .reading svg').count(),10);
    assert.equal(await page.locator('#checks tr').count(),4);
    for(const m of state.markets){
      assert(Number.isInteger(m.above_cost.completed)&&Number.isInteger(m.below_cost.completed));
      if(m.signal?.net_bp!=null)
        assert(Math.abs(m.signal.net_bp-(m.signal.gross_bp-m.signal.cost_bp))<1e-8);
    }
    assert.match(await page.innerText('#matrix'),/BTC[\s\S]*ETH/);
    assert.match(await page.innerText('#matrix'),/Net opportunity/);
    assert.doesNotMatch(await page.innerText('#matrix'),/undefined|NaN|Infinity/);
    await page.screenshot({path:'/tmp/meridian-large.png',fullPage:true});
    await page.selectOption('#filter','filtered');
    const rows=await page.locator('#events tr td:nth-child(3)').allTextContents();
    assert(rows.every(v=>v==='Filtered'));
    await page.selectOption('#filter','checks');
    const checks=await page.locator('#events tr td:nth-child(3)').allTextContents();
    assert(checks.every(v=>v==='Forecast'));
    await page.selectOption('#filter','all');
    const download=page.waitForEvent('download');
    await page.click('#export');
    const file=await download;
    assert.match(file.suggestedFilename(),/\.csv$/);
    const csv=await fs.readFile(await file.path(),'utf8');
    assert.match(csv,/signal_depletion_per_s,signal_impact_bp,signal_absorption,signal_peer_gap_bp,signal_recovery/);
    assert.match(csv,/signal_net_bp/);
    await page.setViewportSize({width:375,height:812});
    await page.screenshot({path:'/tmp/meridian-small.png',fullPage:true});
    assert(await page.evaluate(()=>document.body.scrollWidth<=innerWidth));
    assert.deepEqual(errors,[]);
    console.log('Verified ledger, CSV, six signals for both contracts, phone layout, HTTP and JavaScript');
  }finally{await browser.close()}
})().catch(e=>{console.error(e);process.exitCode=1})
