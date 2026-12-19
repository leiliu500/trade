/* Optional browser smoke test: install Playwright externally and expose it via NODE_PATH. */
const {chromium}=require('playwright');
const assert=require('node:assert/strict');
const fs=require('node:fs');
(async()=>{
  const browser=await chromium.launch({headless:true,args:['--no-sandbox']});
  const page=await browser.newPage({viewport:{width:1440,height:1100}});
  const errors=[];page.on('pageerror',e=>errors.push(e.message));
  page.on('console',m=>{if(m.type()==='error'&&!m.text().includes('404'))errors.push(m.text())});
  const base=process.env.DASHBOARD_URL||'http://127.0.0.1:3001';
  await page.goto(base);
  await page.waitForFunction(()=>document.querySelector('#equity').textContent.includes('$'));
  assert.equal((await page.request.post(base+'/api/state')).status(),405);
  assert.equal((await page.request.get(base+'/api/session?id=invalid')).status(),400);
  assert.equal((await page.request.get(base+'/healthz')).status(),200);
  assert.equal(await page.locator('.market-card').count(),2);
  assert.equal(await page.locator('.market-card .signal').count(),12);
  const current=await (await page.request.get(base+'/api/state')).json();
  assert.equal(current.strategy_version,'pulse-multiwindow-v2');
  assert.equal(current.opportunity_version,'volatility-opportunities-v1');
  assert.equal(await page.locator('.research-block').count(),2);
  for(const m of current.markets){assert(Number.isFinite(m.flow_alignment));assert(Number.isFinite(m.quote_response));assert(Number.isFinite(m.cost_coverage));assert(Number.isFinite(m.opportunity.momentum_threshold_bps));}
  await page.locator('[data-window="60"]').click();
  await page.locator('#chart').hover();
  await page.locator('#events-tab').click();
  assert(await page.locator('#events-view').isVisible());
  await page.locator('#event-filter').selectOption('feed');
  assert((await page.locator('.event').count())>0);
  await page.locator('#fills-tab').click();
  const download=page.waitForEvent('download');await page.locator('#export').click();
  assert((await download).suggestedFilename().endsWith('.csv'));
  fs.mkdirSync('test-results',{recursive:true});
  await page.evaluate(()=>window.scrollTo({top:0,behavior:'instant'}));
  await page.screenshot({path:'test-results/dashboard-desktop.png',fullPage:true});
  const options=await page.locator('#session option').evaluateAll(opts=>opts.map(o=>o.value));
  if(options.length>1){await page.locator('#session').selectOption(options[1]);await page.waitForFunction(()=>document.querySelector('#mode').textContent.includes('ARCHIVE'));}
  await page.locator('#session').selectOption('live');
  await page.setViewportSize({width:390,height:844});
  await page.evaluate(()=>window.scrollTo({top:0,behavior:'instant'}));
  await page.waitForTimeout(1200);
  assert(await page.evaluate(()=>document.documentElement.scrollWidth<=window.innerWidth),'mobile viewport overflows');
  await page.screenshot({path:'test-results/dashboard-mobile.png',fullPage:true});
  assert.deepEqual(errors,[]);
  await browser.close();console.log('PASS: live rendering, chart window, tabs, filter, CSV download, session history, mobile layout, no browser errors');
})().catch(e=>{console.error(e);process.exit(1)});
