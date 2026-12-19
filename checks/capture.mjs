// Optional public data capture for the offline C replay. Node 22+.
import {createWriteStream} from 'node:fs';
const [path,seconds='300']=process.argv.slice(2);
const out=createWriteStream(path,{flags:'wx'});
const socket=new WebSocket('wss://uws.kraken.com/v2/public');
let rows=0;
const record=data=>out.write(Date.now()+' '+data+'\n');
socket.onopen=()=>{
  for(const channel of ['book','ticker','trade'])
    socket.send(JSON.stringify({method:'subscribe',params:{channel,asset_class:'derivatives',
      symbol:['PF_XBTUSD','PF_ETHUSD'],snapshot:channel!=='trade',...(channel==='book'?{depth:10}:{})}}));
};
socket.onmessage=({data})=>{record(data); rows++};
socket.onerror=e=>console.error(e.message);
const timer=setInterval(()=>{if(socket.readyState===1)socket.send('{"method":"ping"}')},25000);
const stop=setTimeout(()=>socket.close(),1000*Number(seconds));
socket.onclose=()=>{clearTimeout(stop);clearInterval(timer);out.end();console.log(rows,'public messages');if(!rows)process.exitCode=1};
