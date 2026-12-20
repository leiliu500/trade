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
    assert.equal(state.strategy,'dual-research-7');
    assert.equal('options_asof' in state,false);
    assert.equal(state.benchmarks.length,2);
    assert.equal(state.research_control.candidate_budget,48);
    assert.equal(await page.locator('#benchmarks article').count(),2);
    assert.equal(state.benchmarks[0].api_calls,0);
    assert.equal(state.benchmarks[0].input_tokens+state.benchmarks[0].output_tokens,0);
    assert.doesNotMatch(JSON.stringify(state),/sk-proj-|RESEARCH_CONTROL_TOKEN/);
    for(const b of state.benchmarks){
      assert.equal(b.account.deposit,state.deposit);
      for(const m of b.account.markets){
        assert(m.research.candidates<=48);
        const r=m.research;
        assert.equal(r.qualification_version,2);
        const expected=r.hold_s>=900?[4,2,2]:r.hold_s>=300?[8,3,2]:[12,4,4];
        assert.deepEqual([r.minimum_training_trades,r.minimum_test_trades,r.required_active_quarters],expected);
        assert.equal(r.model_ttl_ms,3*3600000);assert.equal(r.forward_review_rows,7200);
      }
    }
    assert.equal((await page.request.post(url+'/api/research/control',{data:{llm_enabled:false}})).status(),401);
    assert.doesNotMatch(await page.innerText('#benchmarks'),/undefined|NaN|Infinity/);
    assert.equal(await page.locator('#funnels article').count(),4);
    assert.equal(await page.locator('#funnels .funnel-stages').count(),8);
    assert.doesNotMatch(await page.innerText('#funnels'),/undefined|NaN|Infinity/);
    const reconcile=f=>{
      assert.equal(f.entry_ready_checks+f.blockers.reduce((n,b)=>n+b.count,0),f.evaluations);
      assert(f.evaluations>=f.usable_inputs&&f.usable_inputs>=f.predictions_above_costs&&f.predictions_above_costs>=f.entry_signals);
      assert.equal(Object.values(f.cancellation_reasons).reduce((a,b)=>a+b,0),f.entries_cancelled);
      assert.equal(Object.values(f.rejection_reasons).reduce((a,b)=>a+b,0),f.entries_rejected);
    };
    for(const b of state.benchmarks)for(const m of b.account.markets){
      reconcile(m.opportunity_funnel);
      assert.equal(m.opportunity_funnel.entry_fills,m.decision.entry_fills);
      reconcile(m.research.search.funnel);
    }
    assert.equal((await page.request.get(url+'/api/research/candidates?engine=invalid&symbol=PF_XBTUSD')).status(),400);
    assert.equal((await page.request.get(url+'/api/research/candidates')).status(),400);
    await page.locator('#candidate-details summary').first().click();
    await page.waitForSelector('#candidate-rows tr');
    const candidateCounts=new Map();
    for(const engine of ['deterministic','llm'])for(const symbol of ['PF_XBTUSD','PF_ETHUSD']){
      const response=await page.request.get(url+'/api/research/candidates?engine='+engine+'&symbol='+symbol);
      if(response.status()===202){
        const pending=await response.json();assert.equal(pending.state,'waiting_for_training_checkpoint');assert.deepEqual(pending.candidate_audit,[]);continue;
      }
      assert.equal(response.status(),200);
      const detail=await response.json();assert.equal(detail.engine,engine);assert.equal(detail.symbol,symbol);
      assert(detail.candidate_audit.length>0&&detail.candidate_audit.length<=48);assert.equal(detail.search.requested,detail.candidate_audit.length);
      candidateCounts.set(engine+symbol,detail.candidate_audit.length);
      for(const c of detail.candidate_audit)assert(['microstructure','trend','breakout','mean_reversion'].includes(c.family));
      assert.equal(detail.search.evaluated+detail.search.insufficient_labels,detail.search.requested);
      assert.equal(detail.candidate_audit.filter(c=>c.evaluated).length,detail.search.evaluated);
      assert.equal(detail.candidate_audit.reduce((n,c)=>n+(c.training?.funnel.entry_fills||0),0),detail.search.funnel.entry_fills);
      for(const c of detail.candidate_audit){
        if(c.evaluated)reconcile(c.training.funnel);
        else assert.equal(c.status,'insufficient_labels');
      }
    }
    await page.selectOption('#candidate-engine','llm');
    await page.selectOption('#candidate-symbol','PF_ETHUSD');
    await page.click('#candidate-refresh');
    await page.waitForFunction(()=>/llm · PF_ETHUSD|Waiting for a persisted training checkpoint/.test(document.getElementById('candidate-status').textContent));
    if(candidateCounts.has('llmPF_ETHUSD')){
    assert.equal(await page.locator('#candidate-rows>tr').count(),candidateCounts.get('llmPF_ETHUSD'));
    assert.doesNotMatch(await page.innerText('#candidate-rows'),/undefined|NaN|Infinity/);
    const candidateDownload=page.waitForEvent('download');await page.click('#candidate-export');
    const candidateFile=await candidateDownload;
    assert.match(candidateFile.suggestedFilename(),/candidates-llm-PF_ETHUSD/);
    const candidateCsv=await fs.readFile(await candidateFile.path(),'utf8');
    assert.match(candidateCsv,/candidate_id,family,hold_s/);
    assert.match(candidateCsv,/usable_inputs,predictions_above_costs,entry_signals,entries_queued,entry_fills/);
    }else assert.equal(await page.locator('#candidate-export').isDisabled(),true);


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
    btc.adaptive=true;btc.research.family='trend';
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
    assert.match(studies[0],/Candidate familytrend/);
    assert.match(studies[0],/Model move \/ threshold/);
    assert.match(studies[0],/Test 2/);
    assert.match(studies[0],/stressed model/);
    assert.match(studies[1],/Awaiting qualification/);
    assert.match(studies[1],/Failed unseen activity, profit or stress/);
    assert(await page.evaluate(()=>document.body.scrollWidth<=innerWidth));
    assert.deepEqual(errors,[]);
    console.log('Verified family labels, training/waiting states, per-engine funnels, candidate audits, dashboard controls and phone layout');
  }finally{await browser.close()}
})().catch(e=>{console.error(e);process.exitCode=1})
