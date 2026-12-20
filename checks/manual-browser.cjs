// PAPER_TRADE_TEST=1 opts into small, isolated manual paper round trips.
const assert=require('node:assert/strict');
const fs=require('node:fs/promises');
const {chromium}=require('playwright');
(async()=>{
  const browser=await chromium.launch({args:['--no-sandbox']});
  const page=await browser.newPage({viewport:{width:1320,height:930}});
  const errors=[];page.on('pageerror',e=>errors.push(e.message));
  const url=process.env.DESK_URL||'http://127.0.0.1:3001';
  const state=async()=>await (await page.request.get(url+'/api/state')).json();
  let headers,initial;
  try{
    await page.goto(url);await page.waitForSelector('#manual-cards article');
    assert.equal(await page.locator('#manual-cards article').count(),2);
    assert.doesNotMatch(await page.innerText('#manual-trading'),/undefined|NaN|Infinity/);
    initial=await state();assert.equal(initial.manual.role,'manual_discretionary');
    assert.equal(initial.manual.deposit,initial.deposit);
    for(const path of ['/api/manual/order?run=1&request_id=manual-unauthorized','/api/manual/quote?symbol=PF_XBTUSD&side=buy&usd=25'])
      assert.equal((await page.request.get(url+path)).status(),401);
    assert.equal((await page.request.post(url+'/api/manual/order',{data:{}})).status(),401);
    if(process.env.PAPER_TRADE_TEST==='1'){
      assert(initial.manual.markets.every(m=>!m.units&&!m.order),'Smoke test requires a flat manual account');
      const env=await fs.readFile('.env','utf8');
      const token=env.split(/\r?\n/).find(x=>x.startsWith('RESEARCH_CONTROL_TOKEN=')).slice('RESEARCH_CONTROL_TOKEN='.length).replace(/^['"]|['"]$/g,'');
      headers={Authorization:'Bearer '+token};
      const post=body=>page.request.post(url+'/api/manual/order',{headers,data:body});
      const body={run:initial.run,request_id:'manual-browser-invalid',symbol:'PF_XBTUSD',action:'buy',usd:25,quote_ms:Date.now()};
      for(const bad of [{...body,usd:-1},{...body,usd:'25'},{...body,symbol:'UNKNOWN'},{...body,action:'withdraw'},{...body,extra:1}])assert.equal((await post(bad)).status(),400);
      assert.equal((await post({...body,run:initial.run-1})).status(),409);
      const submissions=[];
      page.on('request',req=>{if(req.url().endsWith('/api/manual/order')&&req.method()==='POST')submissions.push(req.postDataJSON());});
      await page.fill('#manual-token',token);
      for(let i=0;i<2;i++){
        await page.fill('#manual-usd-'+i,'25');
        await page.click('#manual-'+(i?'sell':'buy')+'-'+i);
        await page.waitForSelector('#manual-review[open]');
        assert.match(await page.innerText('#manual-review-detail'),/Estimated round-trip cost/);
        await page.click('#manual-confirm');
        await page.waitForFunction(()=>document.getElementById('manual-result').textContent.includes(' · filled · '),null,{timeout:15000});
        await page.waitForFunction(async index=>{const s=await(await fetch('/api/state')).json();return s.manual.markets[index].units!==0;},i,{timeout:10000});
        const opened=await state();assert(opened.manual.markets[i].units*(i?-1:1)>0);
        assert(Math.abs(opened.manual.markets[i].units)*opened.manual.markets[i].entry<=25.000001);
        const submitted=submissions.at(-1);assert.equal(submitted.action,i?'sell':'buy');
        const duplicate=await post(submitted);assert.equal(duplicate.status(),200);assert.equal((await duplicate.json()).duplicate,true);
        assert.equal((await post({...submitted,usd:26})).status(),409);
        assert.equal((await state()).manual.fills,opened.manual.fills);
        await page.click('#manual-close-'+i);
        await page.waitForFunction(()=>document.getElementById('manual-result').textContent.includes(' · exit_fill · '),null,{timeout:15000});
        await page.waitForFunction(async index=>{const s=await(await fetch('/api/state')).json();return !s.manual.markets[index].units&&!s.manual.markets[index].order;},i,{timeout:15000});
      }
      const after=await state();assert.equal(after.run,initial.run);
      assert.equal(after.manual.closed-initial.manual.closed,2);
      assert(after.manual.fills-initial.manual.fills>=4);assert(after.manual.fees>initial.manual.fees);
      assert(after.manual.events.some(e=>e.request_id&&e.kind==='Open long'));
      assert(after.manual.events.some(e=>e.request_id&&e.kind==='Open short'));
      for(const account of [after,...after.benchmarks.map(b=>b.account)])assert(!account.events.some(e=>e.request_id));
      assert.equal(await page.inputValue('#manual-token'),'');
      assert.equal(await page.evaluate(()=>localStorage.length+sessionStorage.length),0);
      console.log(JSON.stringify({run:after.run,manual_fills:after.manual.fills,manual_closed:after.manual.closed,manual_pnl:after.manual.pnl,manual_fees:after.manual.fees,automated_fills:[after.fills,...after.benchmarks.map(b=>b.account.fills)]}));
    }
    await page.selectOption('#account-filter','manual');
    await page.screenshot({path:'/tmp/meridian-manual-desktop.png',fullPage:true});
    await page.setViewportSize({width:375,height:812});
    assert(await page.evaluate(()=>document.body.scrollWidth<=innerWidth));
    await page.screenshot({path:'/tmp/meridian-manual-mobile.png',fullPage:true});
    assert.deepEqual(errors,[]);
    console.log('Verified manual controls, authentication, separate account and responsive layout');
  }finally{
    if(headers){
      const s=await state();
      for(const m of s.manual.markets)if(m.units&&!m.order)
        await page.request.post(url+'/api/manual/order',{headers,data:{run:s.run,request_id:'manual-smoke-cleanup-'+Date.now()+'-'+m.asset,symbol:m.symbol,action:'close'}});
    }
    await browser.close();
  }
})().catch(e=>{console.error(e);process.exitCode=1;});
