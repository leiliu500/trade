const assert=require('node:assert/strict');
const {chromium}=require('playwright');
(async()=>{
  const browser=await chromium.launch({args:['--no-sandbox']});
  try{
    const page=await browser.newPage({viewport:{width:1320,height:930}});
    const errors=[];
    page.on('pageerror',e=>errors.push(e.message));
    const url=process.env.DESK_URL||'http://127.0.0.1:3001';
    await page.goto(url);
    await page.waitForSelector('#rows tr:nth-child(2)');
    assert.equal(await page.locator('.card').count(),2);
    assert.equal((await page.request.post(url+'/api/state')).status(),405);
    assert.equal((await page.request.get(url+'/healthz')).status(),200);
    await page.screenshot({path:'/tmp/meridian-large.png',fullPage:true});
    await page.selectOption('#asset','ETH');
    await page.selectOption('#type','put');
    const rows=await page.locator('#rows tr td:nth-child(2)').allTextContents();
    assert(rows.length>0&&rows.every(v=>v==='put'));
    assert.match(await page.innerText('#stats'),/ETH/);
    await page.selectOption('#filter','fills');
    const download=page.waitForEvent('download');
    await page.click('#export');
    assert.match((await download).suggestedFilename(),/\.csv$/);
    await page.setViewportSize({width:375,height:812});
    await page.screenshot({path:'/tmp/meridian-small.png',fullPage:true});
    assert(await page.evaluate(()=>document.body.scrollWidth<=innerWidth));
    assert.deepEqual(errors,[]);
    console.log('Verified ledger, CSV, options filters, phone layout, HTTP and JavaScript');
  }finally{await browser.close()}
})().catch(e=>{console.error(e);process.exitCode=1})
