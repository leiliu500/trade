// Run against the deployed dashboard. Requires Playwright and Chromium.
const assert = require('node:assert/strict');
const {chromium} = require(process.env.PLAYWRIGHT_MODULE || 'playwright');
const base = process.env.DASHBOARD_URL || 'http://127.0.0.1:3001';

(async () => {
  const browser = await chromium.launch({headless:true, executablePath:process.env.CHROMIUM_PATH || undefined, args:['--no-sandbox']});
  const context = await browser.newContext({viewport:{width:1440,height:1080},reducedMotion:'reduce'});
  const page = await context.newPage(),errors=[];
  page.on('pageerror',e=>errors.push(e.message));
  try {
    await page.goto(base);
    await page.waitForFunction(()=>document.getElementById('equity').textContent.includes('$'));
    await page.waitForFunction(()=>document.getElementById('exec-engine').textContent.includes('validated ticks'));
    const api = await (await page.request.get(base+'/api/snapshot')).json();
    assert.equal(api.database_ok,true);
    assert.ok(api.runtime.ticks>0);
    assert.equal(api.agent_performance.length,2);
    assert.equal(api.agent_performance.reduce((sum,p)=>sum+p.entries,0),api.account.entries);
    assert.equal(api.agent_performance.reduce((sum,p)=>sum+p.closed,0),api.account.exits);
    assert.ok(Math.abs(api.agent_performance.reduce((sum,p)=>sum+p.net_pnl,0)-api.account.realized_net)<1e-8);
    assert.equal(api.agent_performance.reduce((sum,p)=>sum+p.exits_decided,0),api.account.exits);
    assert.ok(api.fills.every(f=>['ai','deterministic','unknown'].includes(f.entry_agent)));
    assert.ok(api.fills.filter(f=>f.kind==='close').every(f=>f.exit_agent==='deterministic'));
    assert.equal(await page.locator('.performance-card').count(),2);
    assert.ok((await page.locator('#exec-engine').textContent()).includes('validated ticks'));
    assert.ok((await page.locator('#exec-memory').textContent()).includes('connected'));
    assert.equal(api.supervisor.state.audit.ok,true);
    assert.ok(api.supervisor.state.audit.closed>0);
    assert.ok(api.runtime.effective_policy.config.tool_costs);
    assert.ok((await page.locator('#review-audit').textContent()).startsWith('Passed'));
    assert.ok((await page.locator('#review-settings').textContent()).includes('Pulse / recoil thresholds'));
    assert.ok(api.fills.every(f=>Number.isInteger(f.policy_version)));
    assert.equal(await page.locator('.latency-card').count(),3);
    assert.ok(api.runtime.agent_latency.deterministic.decision.count>0);
    assert.ok(api.supervisor.state.latency.execution.count>0);
    assert.ok((await page.locator('.latency-card.reviewer [data-metric="trading"]').textContent()).includes('N/A · reviewer does not trade'));
    assert.ok((await page.locator('.latency-card.deterministic [data-metric="decision"] .latency-summary').textContent()).includes('p95'));
    assert.ok(!JSON.stringify(api.supervisor.state.latency).includes('_samples_ms'));
    await page.locator('.review-history summary').filter({hasText:'Review history'}).click();
    assert.ok(await page.locator('#review-history .review-item').count()>0);
    await page.locator('#agent-filter').selectOption('ai');
    const aiRows=await page.locator('#fills-body tr').allTextContents();
    assert.ok(aiRows.every(row=>row.includes('AI Agent')||row.includes('No fills match')));
    await page.locator('#agent-filter').selectOption('deterministic');
    assert.ok((await page.locator('#fills-body tr').allTextContents()).every(row=>row.includes('Deterministic Agent')||row.includes('No fills match')));
    await page.locator('#agent-filter').selectOption('all');
    assert.ok(!JSON.stringify(api).includes('postgresql://'));
    assert.ok(!JSON.stringify(api).includes('OPENAI_API_KEY'));
    const before=await page.evaluate(()=>snapshot.server_ms);
    await page.waitForFunction(value=>snapshot.server_ms>value,before);
    await page.locator('[data-filter="close"]').click();
    const exits=await page.locator('#fills-body tr').allTextContents();
    assert.ok(exits.length>0&&exits.every(row=>row.includes('EXIT')));
    await page.locator('[data-filter="open"]').click();
    const entries=await page.locator('#fills-body tr').allTextContents();
    assert.ok(entries.every(row=>row.includes('ENTRY')));
    await page.locator('[data-filter="all"]').click();
    await page.locator('[data-mode="pnl"]').click();
    assert.equal(await page.locator('#chart-legend').textContent(),'Net P&L');
    await page.locator('[data-range="15m"]').click();
    assert.equal(await page.locator('[data-range="15m"]').getAttribute('aria-pressed'),'true');
    await page.locator('[data-mode="equity"]').click();
    await page.locator('[data-range="1h"]').click();
    await page.locator('#equity-chart').hover();
    await page.waitForFunction(()=>!document.getElementById('chart-tip').hidden);
    await page.mouse.move(0,0);
    const downloadEvent=page.waitForEvent('download');
    await page.locator('.export-button[href="/api/fills.csv"]').click();
    const download=await downloadEvent;
    assert.equal(download.suggestedFilename(),'perplab-fills.csv');
    const csv=await (await page.request.get(base+'/api/fills.csv')).text();
    assert.ok(csv.startsWith('id,time_ms,kind,side,skill,price,qty,fee,net,reason'));
    assert.ok(csv.split('\n')[0].includes('entry_agent,decision_agent,exit_agent,ai_influence'));
    const auditCSV=await (await page.request.get(base+'/api/opportunities.csv')).text();
    assert.ok(auditCSV.startsWith('run_id,time_ms,policy_version,entry_gate,ai_state,ai_request_id'));
    assert.equal(await page.locator('.schedule-lane').count(),2);
    assert.ok(api.opportunity_audit.recent.length>0);
    assert.ok(api.opportunity_audit.recent.every(r=>r.payload.gate&&r.payload.ai_state));
    assert.ok((await page.locator('#schedule-summary').textContent()).includes('Main'));
    assert.ok(api.supervisor.state.loss_diagnostics.deterministic.closed>0);
    assert.ok((await page.locator('#loss-breakdown').textContent()).includes('Gross before fees and funding'));
    assert.ok((await page.locator('#cost-gate-detail').textContent()).includes('price confirmation'));
    assert.ok(api.opportunity_audit.recent.some(r=>typeof r.payload.det_cost_gate_enabled==='boolean'));
    await page.locator('#refresh').click();
    await page.waitForFunction(()=>!document.getElementById('refresh').disabled);
    await page.locator('nav a[href="#agents"]').click();
    assert.ok(page.url().endsWith('#agents'));
    await page.locator('nav a[href="#overview"]').click();
    await page.locator('#loss-diagnostics').screenshot({path:'/tmp/perplab-deterministic-indicators.png'});
    await page.screenshot({path:'/tmp/perplab-dashboard-desktop.png',fullPage:true});
    await page.setViewportSize({width:390,height:844});
    await page.screenshot({path:'/tmp/perplab-dashboard-mobile.png',fullPage:true});
    assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth<=window.innerWidth),true,'Mobile page must not overflow horizontally');
    await page.locator('nav a[href="#trades"]').click();
    assert.ok(page.url().endsWith('#trades'));

    // The same UI must retain the last data and clearly label database failure.
    const offline=await context.newPage();
    const failed={...api,database_ok:false,error:'Database unavailable. Displaying the last received snapshot.'};
    await offline.route('**/api/snapshot',route=>route.fulfill({json:failed}));
    await offline.route('**/api/events',route=>route.fulfill({status:200,contentType:'text/event-stream',body:`retry: 60000\n\nevent: snapshot\ndata: ${JSON.stringify(failed)}\n\n`}));
    await offline.goto(base);
    await offline.waitForFunction(()=>document.getElementById('equity').textContent.includes('$'));
    assert.equal(await offline.locator('#notice').isVisible(),true);
    assert.notEqual(await offline.locator('#connection').textContent(),'LIVE');
    await offline.close();

    const empty=await context.newPage();
    const initial={server_ms:Date.now(),database_ok:true,last_success_ms:Date.now(),account:null,runtime:{},fills:[],history:[]};
    await empty.route('**/api/snapshot',route=>route.fulfill({json:initial}));
    await empty.route('**/api/events',route=>route.fulfill({status:200,contentType:'text/event-stream',body:`retry: 60000\n\nevent: snapshot\ndata: ${JSON.stringify(initial)}\n\n`}));
    await empty.goto(base);
    await empty.waitForFunction(()=>snapshot!==null);
    assert.equal(await empty.locator('#equity').textContent(),'—');
    assert.equal(await empty.locator('#notice').isVisible(),true);
    await empty.close();

    // AI entry ownership remains AI even when deterministic rules make the exit.
    const attribution=await context.newPage();
    const mixed={...api,fills:[{id:100,time_ms:Date.now(),kind:'close',side:1,skill:'ai',price:50000,qty:.001,fee:.025,net:2,reason:'take_profit',entry_agent:'ai',decision_agent:'deterministic',exit_agent:'deterministic',ai_influence:'none'}]};
    await attribution.route('**/api/snapshot',route=>route.fulfill({json:mixed}));
    await attribution.route('**/api/events',route=>route.fulfill({status:200,contentType:'text/event-stream',body:`retry: 60000\n\nevent: snapshot\ndata: ${JSON.stringify(mixed)}\n\n`}));
    await attribution.goto(base);
    await attribution.waitForFunction(()=>document.querySelector('#fills-body').textContent.includes('AI Agent'));
    const cells=await attribution.locator('#fills-body tr:first-child td').allTextContents();
    assert.equal(cells[2],'AI Agent');
    assert.ok(cells[3].includes('Deterministic Agent'));
    await attribution.close();

    // Distinct agent/stage values, units, and absent history must not become shared or zero timings.
    const timingPage=await context.newPage();
    const metric=(last)=>({last_ms:last,mean_ms:last/2,p95_ms:last*2,count:10,window_count:10,observed_ms:Date.now()});
    const timed={...api,runtime:{...api.runtime,agent_latency:{started_ms:Date.now(),
      deterministic:{decision:metric(.004),execution:metric(.002),persistence:metric(3),trading:metric(5)},
      ai:{decision:metric(1500),execution:metric(.003),persistence:metric(4),trading:metric(6),signal_to_fill:metric(20000),worker_started_ms:Date.now()}}},
      supervisor:{...api.supervisor,state:{...api.supervisor.state,latency:{execution:metric(25),decision:metric(2000)}}}};
    await timingPage.route('**/api/snapshot',route=>route.fulfill({json:timed}));
    await timingPage.route('**/api/events',route=>route.fulfill({status:200,contentType:'text/event-stream',body:`retry: 60000\n\nevent: snapshot\ndata: ${JSON.stringify(timed)}\n\n`}));
    await timingPage.goto(base);
    await timingPage.waitForFunction(()=>document.querySelectorAll('.latency-card').length===3);
    assert.equal(await timingPage.locator('.latency-card.deterministic [data-metric="decision"] .latency-value').textContent(),'4.00 µs');
    assert.equal(await timingPage.locator('.latency-card.ai [data-metric="decision"] .latency-value').textContent(),'1.50 s');
    assert.equal(await timingPage.locator('.latency-card.ai [data-metric="trading"] .latency-value').textContent(),'6.00 ms');
    assert.equal(await timingPage.locator('.latency-card.ai [data-metric="signal_to_fill"] .latency-value').textContent(),'20.00 s');
    assert.equal(await timingPage.locator('.latency-card.reviewer [data-metric="decision"] .latency-value').textContent(),'2.00 s');
    await timingPage.evaluate(()=>{snapshot.runtime.agent_latency.ai.execution=null;snapshot.supervisor.state.latency.decision=null;renderAgentLatency();});
    assert.equal(await timingPage.locator('.latency-card.ai [data-metric="execution"] .latency-value').textContent(),'—');
    assert.ok((await timingPage.locator('.latency-card.reviewer [data-metric="decision"] .latency-summary').textContent()).includes('Awaiting'));
    await timingPage.close();
    assert.deepEqual(errors,[]);
    console.log('PASS browser: per-agent latency and units, missing samples, attribution, performance reconciliation, execution monitoring, live updates, filters, chart controls, CSV, mobile layout, offline and empty states.');
  } finally {await browser.close();}
})().catch(error=>{console.error(error);process.exit(1);});
