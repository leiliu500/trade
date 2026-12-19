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
    assert.equal(state.strategy,'adaptive-perpetuals-4');
    assert.equal('options_asof' in state,false);
    assert.equal(await page.locator('#matrix .signal-row').count(),6);
    assert.equal(await page.locator('#matrix .reading').count(),10);
    assert.equal(await page.locator('#matrix .reading svg').count(),10);
    assert.equal(await page.locator('#checks tr').count(),4);
    assert.equal(await page.locator('#studies article').count(),2);
    assert.equal(await page.locator('#studies progress').count(),2);
    assert.doesNotMatch(await page.innerText('#studies'),/undefined|NaN|Infinity/);
    for(const m of state.markets){
      assert.equal(m.research.required,28800);
      assert.equal(m.research.training_rows,14400);
      assert.equal(m.research.horizons.length,5);
      assert(m.research.rows>=0&&m.research.rows<=m.research.required);
      if(m.adaptive) assert(m.last_trial.approved&&m.last_trial.validation.length===2);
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
    assert.match(csv,/signal_model_id,signal_model_move_bp,signal_model_threshold_bp/);
    await page.setViewportSize({width:375,height:812});
    await page.screenshot({path:'/tmp/meridian-small.png',fullPage:true});
    assert(await page.evaluate(()=>document.body.scrollWidth<=innerWidth));
    // Exercise the conditional dashboard without writing a model to the desk.
    const fixture=structuredClone(state);
    const [btc,eth]=fixture.markets;
    btc.adaptive=true;
    const comparison={candidate:{valid:true,trades:6,net_usd:8},baseline:{valid:true,trades:4,net_usd:2},
      stressed_candidate:{valid:true,trades:5,net_usd:4},stressed_baseline:{valid:true,trades:4,net_usd:1}};
    btc.last_trial={approved:true,tested:state.now-10000,expires:state.now+10000,
      reason:'Passed activity, profit and stress',validation:[comparison,comparison]};
    btc.signal={...btc.signal,model_id:btc.last_trial.tested,model_move_bp:-20,model_threshold_bp:15};
    eth.adaptive=false;
    eth.last_trial={tested:state.now-10000,reason:'Failed unseen activity, profit or stress',validation:[comparison,comparison]};
    await page.route('**/api/state',route=>route.fulfill({json:fixture}));
    await page.reload();
    await page.waitForSelector('#studies progress');
    const studies=await page.locator('#studies article').allTextContents();
    assert.match(studies[0],/Validated model/);
    assert.match(studies[0],/Model move \/ threshold/);
    assert.match(studies[0],/Test 2/);
    assert.match(studies[0],/stressed model/);
    assert.match(studies[1],/Baseline/);
    assert.match(studies[1],/Failed unseen activity, profit or stress/);
    assert(await page.evaluate(()=>document.body.scrollWidth<=innerWidth));
    assert.deepEqual(errors,[]);
    console.log('Verified ledger, CSV, six signals for both contracts, phone layout, HTTP and JavaScript');
  }finally{await browser.close()}
})().catch(e=>{console.error(e);process.exitCode=1})
