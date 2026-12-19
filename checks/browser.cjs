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
    assert.equal(state.strategy,'dual-research-5');
    assert.equal('options_asof' in state,false);
    assert.equal(state.benchmarks.length,2);
    assert.equal(state.research_control.candidate_budget,48);
    assert.equal(await page.locator('#benchmarks article').count(),2);
    assert.equal(state.benchmarks[0].api_calls,0);
    assert.equal(state.benchmarks[0].input_tokens+state.benchmarks[0].output_tokens,0);
    assert.doesNotMatch(JSON.stringify(state),/sk-proj-|RESEARCH_CONTROL_TOKEN/);
    for(const b of state.benchmarks){
      assert.equal(b.account.deposit,state.deposit);
      for(const m of b.account.markets)assert(m.research.candidates<=48);
    }
    assert.equal((await page.request.post(url+'/api/research/control',{data:{llm_enabled:false}})).status(),401);
    assert.doesNotMatch(await page.innerText('#benchmarks'),/undefined|NaN|Infinity/);

    assert.equal(await page.locator('#matrix .signal-row').count(),6);
    assert.equal(await page.locator('#matrix .reading').count(),10);
    assert.equal(await page.locator('#matrix .reading svg').count(),10);
    assert.equal(await page.locator('#checks tr').count(),4);
    assert.equal(await page.locator('#studies article').count(),4);
    assert.equal(await page.locator('#studies progress').count(),4);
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
    await page.selectOption('#account-filter','deterministic');
    const benchmarkRows=await page.locator('#events tr td:nth-child(3)').allTextContents();
    assert(benchmarkRows.every(kind=>!['Observation','Forecast','Filtered'].includes(kind)));
    await page.selectOption('#account-filter','reference');
    if(process.env.CONTROL_TEST==='1'){
      const env=await fs.readFile('.env','utf8');
      const token=env.split(/\r?\n/).find(x=>x.startsWith('RESEARCH_CONTROL_TOKEN=')).slice('RESEARCH_CONTROL_TOKEN='.length).replace(/^['"]|['"]$/g,'');
      const headers={Authorization:'Bearer '+token,'Content-Type':'application/json'};
      const controlUrl=url+'/api/research/control';
      for(const bad of [{llm_enabled:'true'},{max_calls_per_day:0},{api_key:'short'}, {input_usd_per_million:'oops'},{unknown:1}])
        assert.equal((await page.request.post(controlUrl,{headers,data:bad})).status(),400);
      assert.equal((await page.request.post(controlUrl,{headers,data:'{} trailing'})).status(),400);
      assert.equal((await page.request.post(controlUrl,{headers,data:'x'.repeat(5000)})).status(),413);
      const initial=await (await page.request.get(controlUrl)).json();
      try{
        await page.locator('#settings summary').click();
        await page.fill('#operator-token',token);
        await page.uncheck('#det-enabled');await page.uncheck('#llm-enabled');
        await page.click('#save-research');
        await page.waitForFunction(()=>document.getElementById('control-result').textContent==='Applied without restart');
        const disabled=await (await page.request.get(controlUrl)).json();
        assert.equal(disabled.deterministic_enabled,false);assert.equal(disabled.llm_enabled,false);
        assert.equal(await page.inputValue('#operator-token'),'');
        assert.equal(await page.inputValue('#api-key'),'');
        assert.equal(await page.evaluate(()=>localStorage.length+sessionStorage.length),0);
        await page.check('#det-enabled');await page.check('#llm-enabled');
        await page.click('#save-research');
        await page.waitForFunction(()=>document.getElementById('control-result').textContent==='Applied without restart');
        const restored=await (await page.request.get(controlUrl)).json();
        assert(restored.deterministic_enabled&&restored.llm_enabled);
        const after=await (await page.request.get(url+'/api/state')).json();
        assert.equal(after.run,state.run);assert.equal(after.start,state.start);
        for(const b of after.benchmarks)assert.equal(b.account.start,state.benchmarks.find(x=>x.engine===b.engine).account.start);
      }finally{
        const restore=await page.request.post(controlUrl,{headers,data:{deterministic_enabled:initial.deterministic_enabled,llm_enabled:initial.llm_enabled}});
        assert.equal(restore.status(),200);
      }
    }
    await page.setViewportSize({width:375,height:812});
    await page.screenshot({path:'/tmp/meridian-small.png',fullPage:true});
    assert(await page.evaluate(()=>document.body.scrollWidth<=innerWidth));
    // Exercise the conditional dashboard without writing a model to the desk.
    const fixture=structuredClone(state);
    const [btc,eth]=fixture.benchmarks[0].account.markets;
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
    assert.match(studies[1],/Awaiting qualification/);
    assert.match(studies[1],/Failed unseen activity, profit or stress/);
    assert(await page.evaluate(()=>document.body.scrollWidth<=innerWidth));
    assert.deepEqual(errors,[]);
    console.log('Verified dual benchmark dashboard, runtime controls, auth, redaction, ledger, CSV, phone layout and JavaScript');
  }finally{await browser.close()}
})().catch(e=>{console.error(e);process.exitCode=1})
