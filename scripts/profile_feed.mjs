// Research-only public-feed profiler. Node 22+; the trading service remains C.
import {writeFileSync, createWriteStream} from 'node:fs';
const args=process.argv.slice(2);
const option=(key,fallback)=>{const i=args.indexOf(key);return i<0?fallback:args[i+1];};
const seconds=Number(option('--seconds','120'));
if(!Number.isFinite(seconds)||seconds<10||seconds>3600)throw Error('seconds must be 10..3600');
const output=option('--output','/tmp/pulse-feed-profile.json');
const capture=option('--capture','/tmp/pulse-feed-capture.ndjson');
const stream=createWriteStream(capture);
const markets=new Map(['BTC/USD','ETH/USD'].map(s=>[s,{quote:[],trade:[],lags:[],spreads:[],prices:[],lastTrade:0,tradeMessages:0}]));
let started,finished=false,messages=0,heartbeat=0,error=null;
const quantile=(a,q)=>a.length?a[Math.min(a.length-1,Math.floor(q*(a.length-1)))]:null;
function distribution(values){const a=[...values].sort((x,y)=>x-y);return {n:a.length,min:a[0]??null,p50:quantile(a,.5),p95:quantile(a,.95),p99:quantile(a,.99),max:a.at(-1)??null};}
function gaps(a){return a.slice(1).map((t,i)=>t-a[i]);}
function finish(){
  if(finished)return;finished=true;ws.close();stream.end();
  const duration=started?(performance.now()-started)/1000:0;
  const report={started_at:startedWall,seconds:duration,messages,heartbeat,error,markets:{},notes:[
    'Small contemporaneous sample, not evidence of alpha or representative execution latency.',
    'Arrival gaps use the local monotonic clock; apparent exchange-to-receive age includes clock offset.',
    'Trade rows can be batched: zero inter-row gaps are not independent network deliveries.',
    'Absolute midpoint moves use a 100 ms as-of grid, excluding quotes older than 1 second; no fees deducted.'
  ]};
  for(const [symbol,m] of markets){
    const grid=[];let j=0;
    for(let t=0;t<duration*1000;t+=100){while(j+1<m.prices.length&&m.prices[j+1].t<=t)j++;const p=m.prices[j];grid.push(p&&p.t<=t&&t-p.t<=1000?p.mid:null);}
    const moves={};
    for(const h of [100,250,500,1000,5000,15000,30000]){
      // 250 ms is omitted from the 100 ms grid to avoid rounding its horizon.
      if(h%100)continue;
      const v=[];for(let i=0;i+h/100<grid.length;i++)if(grid[i]&&grid[i+h/100])v.push(Math.abs(10000*Math.log(grid[i+h/100]/grid[i])));
      moves[h]=distribution(v);
    }
    report.markets[symbol]={quotes:m.quote.length,quote_updates_per_second:m.quote.length/duration,
      trades:m.trade.length,trade_rows_per_second:m.trade.length/duration,trade_messages:m.tradeMessages,
      quote_arrival_gap_ms:distribution(gaps(m.quote)),trade_row_arrival_gap_ms:distribution(gaps(m.trade)),
      apparent_quote_age_ms:distribution(m.lags),spread_bps:distribution(m.spreads),absolute_midpoint_move_bps:moves};
  }
  writeFileSync(output,JSON.stringify(report,null,2)+'\n');console.log(JSON.stringify(report,null,2));
  setTimeout(()=>process.exit(error?1:0),100);
}
const startedWall=new Date().toISOString();
const ws=new WebSocket('wss://ws.kraken.com/v2');
ws.addEventListener('open',()=>{started=performance.now();
  ws.send(JSON.stringify({method:'subscribe',params:{channel:'ticker',symbol:[...markets.keys()],event_trigger:'bbo',snapshot:true}}));
  ws.send(JSON.stringify({method:'subscribe',params:{channel:'trade',symbol:[...markets.keys()],snapshot:false}}));
  setTimeout(finish,seconds*1000);
});
ws.addEventListener('message',event=>{
  if(finished)return;
  const arrival=performance.now()-started,wall=Date.now();messages++;
  let packet;try{packet=JSON.parse(event.data);}catch{return;}
  stream.write(JSON.stringify({received_ms:wall,elapsed_ms:arrival,packet})+'\n');
  if(packet.channel==='heartbeat'){heartbeat++;return;}
  if(packet.method==='subscribe'&&packet.success===false){error=packet.error;finish();return;}
  if(!Array.isArray(packet.data))return;
  const seen=new Set();
  for(const row of packet.data){const m=markets.get(row.symbol);if(!m)continue;
    if(packet.channel==='ticker'&&row.bid>0&&row.ask>=row.bid){
      const mid=(row.bid+row.ask)/2;
      if(packet.type==='update')m.quote.push(arrival);
      m.prices.push({t:arrival,mid});m.spreads.push(10000*(row.ask-row.bid)/mid);
      const ts=Date.parse(row.timestamp);if(Number.isFinite(ts))m.lags.push(wall-ts);
    }else if(packet.channel==='trade'&&packet.type==='update'&&row.trade_id>m.lastTrade){
      m.lastTrade=row.trade_id;m.trade.push(arrival);seen.add(row.symbol);
    }
  }
  for(const s of seen)markets.get(s).tradeMessages++;
});
ws.addEventListener('error',()=>{error='WebSocket transport error';finish();});
ws.addEventListener('close',()=>{if(!finished){error='Feed closed before requested sampling duration';finish();}});
setTimeout(()=>{if(!started){error='Connection timeout';finish();}},15000);
