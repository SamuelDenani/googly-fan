import { chromium } from 'playwright-core';import http from 'node:http';import fs from 'node:fs';import path from 'node:path';
const dir='public';
const T={'.html':'text/html','.css':'text/css','.js':'text/javascript','.svg':'image/svg+xml','.png':'image/png','.webmanifest':'application/manifest+json'};
fs.mkdirSync('shots',{recursive:true});(async()=>{
 const srv=http.createServer((q,r)=>{const f=path.join(dir,q.url==='/'?'index.html':q.url);if(!fs.existsSync(f)){r.writeHead(404);return r.end();}r.writeHead(200,{'content-type':T[path.extname(f)],'content-security-policy':"default-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'"});r.end(fs.readFileSync(f));}).listen(8123);
 const b=await chromium.launch({channel:'chrome'});
 const cal={center:0,up:15,down:15,reverse:false,hold:false};
 async function go(name,w,h,state,after){
  const c=await b.newContext({viewport:{width:w,height:h},serviceWorkers:'block'});const p=await c.newPage();
  p.on('console',m=>m.type()==='error'&&console.log(name,m.text()));p.on('pageerror',e=>console.log(name,'ERR',e.message));
  let st={type:'state',brokerUp:true,online:true,speed:1,pending:null,arm:'up',armPending:null,calibration:cal,...state};
  await p.routeWebSocket(/\/ws$/,ws=>{ws.onMessage(m=>{m=JSON.parse(m);console.log(name,'sent',JSON.stringify(m));
    if(m.type==='arm')setTimeout(()=>{st={...st,arm:m.arm};ws.send(JSON.stringify(st));ws.send(JSON.stringify({type:'result',arm:m.arm,ok:true}));},300);
    if(m.type==='calibrate'){st={...st,calibration:m.calibration};ws.send(JSON.stringify(st));ws.send(JSON.stringify({type:'result',calibration:true,ok:true}));}});
    ws.send(JSON.stringify(st));});
  await p.goto('http://127.0.0.1:8123/');await p.waitForTimeout(400);
  if(after)await after(p);
  const o=await p.evaluate(()=>[document.documentElement.scrollWidth,innerWidth,document.documentElement.scrollHeight,innerHeight]);console.log(name,o.join());
  await p.screenshot({path:`shots/${name}.jpg`,type:'jpeg',quality:60});await c.close();}
 await go('phone',390,844,{});
 await go('small',360,640,{arm:'center'});
 await go('asking',390,844,{armPending:'down'});
 await go('old',390,844,{arm:null,calibration:null});
 await go('offline',390,844,{online:false,speed:null,arm:null,calibration:null});
 await go('land',844,390,{});
 await go('desk',1280,800,{});
 await go('dialog',390,844,{},async p=>{await p.click('#tune');await p.locator('#up').fill('25');await p.click('#save');await p.waitForTimeout(200);console.log(await p.textContent('#tuning-state'));await p.click('.tests [data-arm=center]');await p.waitForTimeout(500);});
 await go('dialogsmall',360,640,{},async p=>{await p.click('#tune');});
 await b.close();srv.close();
})().catch(e=>{console.error(e.message);process.exit(1)});
