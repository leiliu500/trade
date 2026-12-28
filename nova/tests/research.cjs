const {chromium} = require('playwright');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const stats = (net, closed, wins) => ({closed,wins,net,gross:net+1,fees:1,funding:0});
const snapshot = () => ({
  start:Date.now()-3600000, end:Date.now(),revision:'native-v1',
  costs:{fee:.0005,slip:.0002,option_fee:.1},
  assets:Object.fromEntries(['SPY','QQQ','BTC','ETH','SOL'].map((a,i)=>[a,{
    strategy:a+(i<2?'-1':'-P1'), capital:10000, reason:i===3?'Missing levels <script>bad()</script>':'Waiting for data',
    results:i===0?stats(10,2,1):stats(0,0,0),existing:stats(-5,4,1),
    lifetime:stats(200,100,60), difference:i===0?15:null, samples:15, gaps:0, at:Date.now(),
    drawdown:.005, metrics:i<2?{"8d PCF":.2}:{FEQ:.962,FEG:false},
    recent:i===0?[{instrument:'Short put / long put',reason:'Profit captured',at:Date.now(),
      qty:2,gross:13,fees:1,net:12,funding:0}]:[]
  }]))
});

(async()=>{
  const browser=await chromium.launch({executablePath:process.env.CHROMIUM_PATH,headless:true,args:['--no-sandbox']});
  try{
    const page=await browser.newPage({viewport:{width:1440,height:1100}});
    const errors=[];
    page.on('pageerror',e=>errors.push(e.message));
    let payload=snapshot(), requests=0;
    if(!process.env.NOVA_URL){
      await page.route('**/*',route=>{
        const file=new URL(route.request().url()).pathname.slice(1)||'index.html';
        if(file==='api/research'){
          requests++;
          return payload?route.fulfill({json:payload}):route.fulfill({status:503});
        }
        if(!['index.html','style.css','app.js','research.js'].includes(file))return route.abort();
        return route.fulfill({path:path.join(__dirname,'../dashboard',file)});
      });
    }
    await page.goto(process.env.NOVA_URL||'http://localhost/');
    assert.equal(requests,0);
    await page.locator('#options-tab').press('ArrowRight');
    await page.locator('#research-rows button').first().waitFor({timeout:8000});
    assert.equal(await page.locator('#research-rows button').count(),5);
    assert.equal(await page.locator('#market-panel').isVisible(),false);
    assert.equal(await page.locator('#lottery-panel').isVisible(),false);
    assert.ok(page.url().endsWith('#research'));
    if(!process.env.NOVA_URL){
      const row=page.locator('#research-rows tr').first();
      assert.equal(await row.locator('td').last().textContent(),'$15.00');
      assert.match(await row.textContent(),/50.0%/);
      assert.match(await page.locator('#research-ledger').textContent(),/Profit captured/);
      assert.match(await page.locator('#research-stats').textContent(),/\$200.00/);
      assert.equal(await page.locator('#research-rows tr').last().locator('td').last().textContent(),'—');
    }
    await page.screenshot({path:'/tmp/nova-benchmark-desktop.png',fullPage:true});
    await page.locator('[data-asset=ETH]').click();
    if(!process.env.NOVA_URL){
      assert.match(await page.locator('#research-detail').textContent(),/<script>bad/);
      assert.equal(await page.locator('#research-detail script').count(),0);
    }
    await page.locator('[data-asset=SOL]').click();
    assert.match(await page.locator('#research-detail').textContent(),/full posted margin/);
    for(const width of [768,390,320]){
      await page.setViewportSize({width,height:855});
      assert.ok(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth+1),'overflow at '+width);
      if(width===390)await page.screenshot({path:'/tmp/nova-benchmark-mobile.png',fullPage:true});
    }
    if(!process.env.NOVA_URL){
      await page.locator('#crypto-tab').click();
      payload.end=Date.now()-300000;
      await page.locator('#research-tab').click();
      await page.locator('#research-message').filter({hasText:'stale'}).waitFor({timeout:3000});
      payload=null;
      await page.locator('#options-tab').click();
      await page.locator('#research-tab').click();
      await page.locator('#research-message').filter({hasText:'Update failed'}).waitFor({timeout:3000});
      await page.reload();
      await page.locator('#research-message').filter({hasText:'worker unavailable'}).waitFor({timeout:3000});
      assert.equal(await page.locator('#research-data').isVisible(),false);
      if(process.env.RESEARCH_FIXTURE){
        payload=JSON.parse(fs.readFileSync(process.env.RESEARCH_FIXTURE,'utf8'));
        await page.reload();
        await page.locator('#research-rows button').first().waitFor({timeout:3000});
        await page.setViewportSize({width:1400,height:1000});
        await page.screenshot({path:'/tmp/nova-benchmark-probe.png',fullPage:true});
      }
    }
    assert.deepEqual(errors,[]);
    console.log('Research dashboard, keyboard, state handling and mobile layouts passed');
  }finally{await browser.close();}
})().catch(e=>{console.error(e);process.exitCode=1;});
