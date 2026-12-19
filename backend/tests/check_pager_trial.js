const assert = require("node:assert/strict"), fs = require("node:fs"),vm = require("node:vm");
const html = fs.readFileSync(__dirname+"/../app/templates/pager-trial.html","utf8");
const code = html.split("<script>")[1].split("</script>")[0];
const dom = {};
function elem(){return {children:[],value:"",append(...args){this.children.push(...args)},replaceChildren(){this.children=[]},setAttribute(){},focus(){}}}
for(const [,id] of html.matchAll(/ id="([^"]+)"/g)) {assert(!dom[id]);dom[id]=elem();}
let calls=0,port,chooserError,options;
const env = {TextEncoder,Uint8Array,window:{isSecureContext:true,addEventListener(){}},
  navigator:{serial:{requestPort:async opts=>{calls++; options=opts; if(opts.filters)assert.equal(opts.filters[0].usbVendorId,0x303a); if(chooserError)throw {name:chooserError};if(!port)throw {name:"NotFoundError"};return port}}},
  document:{getElementById:id=>dom[id],createElement:elem,createTextNode:t=>t},setTimeout,clearTimeout};
vm.runInNewContext(code,env);
function reply(cmd,id=9){
 const body = cmd===8 ? [] : [192,219,0,0,0,0,0,0,0,0,0,0,id,0,0,0,1,0,0,0];
 const raw=[1,cmd,body.length+4,0,0,0,0,0,...body,0,0,0,0];
 return [192,...raw.flatMap(v=>v===192?[219,220]:v===219?[219,221]:[v]),192];
}
function fake(bytes, pid=4097){
 let controller;
 const events=[];
 return {events,getInfo:()=>({usbVendorId:0x303a,usbProductId:pid}),
  open:async opt=>{assert.equal(opt.baudRate,115200);events.push("open")},
  close:async function(){assert(!this.readable.locked&&!this.writable.locked);events.push("close")},
  readable:new ReadableStream({start(c){controller=c}}),
  writable:new WritableStream({write(data){
   events.push(Array.from(data));
   const chunk=data[2]===8 ? reply(8) : bytes;
   for(const b of chunk)controller.enqueue(Uint8Array.of(b));
  }})};
}
(async()=>{
 dom.demoTab.onclick();assert.equal(dom.demo.hidden,false);
 dom.draft.value="🪴".repeat(41);dom.draft.oninput();assert(dom.send.disabled);
 dom.draft.value="<b>trail</b>";dom.draft.oninput();dom.net.selectedIndex=1;dom.net.onchange();assert.equal(dom.draft.value,"");
 dom.net.selectedIndex=0;dom.net.onchange();assert.equal(dom.draft.value,"<b>trail</b>");
 dom.composer.onsubmit({preventDefault(){}});dom.swap.onclick();
 assert.equal(dom.feed.children[1].children[1],"<b>trail</b>");assert.equal(dom.feed.children[1].className,"msg");
 dom.reset.onclick();assert.equal(dom.feed.children.length,1);assert.equal(calls,0);
 await dom.probe.onclick();assert.equal(calls,0);
 await dom.find.onclick();assert.match(dom.status.textContent,/No port/);assert.equal(options.filters,undefined);
 chooserError="NotAllowedError";await dom.find.onclick();assert.match(dom.status.textContent,/blocked or denied/);chooserError=null;
 const previous=env.navigator.serial;env.navigator.serial=undefined;
 await dom.find.onclick();assert.match(dom.status.textContent,/Web Serial is unavailable/);assert.equal(dom.find.disabled,false);env.navigator.serial=previous;
 let resolvePort;const original=previous.requestPort;previous.requestPort=opts=>new Promise(resolve=>{resolvePort=resolve;});
 const pending=dom.find.onclick();assert.match(dom.status.textContent,/Waiting for USB port selection/);assert.equal(dom.find.disabled,true);
 resolvePort(fake([]));await pending;assert.match(dom.status.textContent,/USB connection detected/);assert.equal(dom.find.disabled,false);previous.requestPort=original;
 port=fake([]);await dom.find.onclick();assert.deepEqual(port.events,[]);assert.match(dom["usb-device"].textContent,/0x303A/);
 port=fake([],12);await dom.find.onclick();assert.match(dom.status.textContent,/Serial port detected/);assert.deepEqual(port.events,[]);
 dom.checkTab.onclick();assert.equal(dom.check.hidden,false);
 async function probe(){dom.ready.checked=true;dom.ready.onchange();await dom.probe.onclick();assert(!dom.ready.checked&&dom.probe.disabled);return dom.status.textContent}
 port=fake([],12);assert.match(await probe(),/left closed/);assert.deepEqual(port.events,[]);
 port=fake([...reply(8),...reply(20)]);assert.match(await probe(),/ESP32-S3 bootloader responded/);
 assert.deepEqual(port.events,["open",[192,0,8,36,0,0,0,0,0,7,7,18,32,...Array(32).fill(85),192],[192,0,20,0,0,0,0,0,0,192],"close"]);
 port=fake(reply(20,5));assert.match(await probe(),/different chip/);
 const error=reply(20);error[error.length-5]=1;
 for (const bad of [error,[192,1,20,0,192],[192,219,1,192],[192,...Array(65).fill(2)]]) {
  port=fake(bad);assert.match(await probe(),/No valid ROM/);assert.equal(port.events.at(-1),"close");
 }
 port=fake([]);await assert.rejects(env.identify(port,15));await port.close();
 port=fake([]);port.open=async()=>{throw Error()};assert.match(await probe(),/Could not open/);
 assert(!code.match(/fetch\(|sendBeacon|localStorage|sessionStorage|innerHTML|setSignals|XMLHttpRequest/));
 console.log("PASS • local messaging, draft isolation, byte limit, USB permission, packet bytes, split frames, repeated SYNC, escape, chip mismatch, timeout, invalid data and cleanup");
})().catch(e=>{console.error(e);process.exitCode=1});
