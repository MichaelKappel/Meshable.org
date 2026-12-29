// Run the shipped controllers against fake USB, network and a tiny DOM.
const assert=require('node:assert/strict'), vm=require('node:vm'), fs=require('node:fs');
const crypto=require('node:crypto');
const source=name=>fs.readFileSync(__dirname+'/../app/static/'+name+'.js','utf8');
// The website's version, read from its one constant (kept equal to CMakeLists.txt).
const VERSION=fs.readFileSync(__dirname+'/../app/interfaces/http.py','utf8').match(/^SOURCE_VERSION = "([0-9.]+)"$/m)[1];
function element(){
  return {children:[],dataset:{},textContent:'',append(...items){this.children.push(...items);},
    replaceChildren(){this.children=[];},addEventListener(name,fn){this[name]=fn;},
    setAttribute(k,v){this[k]=v;},removeAttribute(k){delete this[k];},closest(){return this;},scrollIntoView(){},
    get innerText(){return this.textContent+this.children.map(x=>typeof x==='string'?x:x.innerText).join('');}};
}
async function run(board,mode){
  const version=VERSION, base='/api/v1/experimental/'+(board==='deck'?'deck/':'')+'a'.repeat(64)+'/';
  const hash=(algo,data)=>crypto.createHash(algo).update(data).digest('hex');
  // Small images that still say what the real ones say: where saved data is
  // and which version and board the program is for.
  const row=(type,kind,offset,size)=>{const r=Buffer.alloc(32);r.writeUInt16LE(0x50aa,0);r[2]=type;r[3]=kind;r.writeUInt32LE(offset,4);r.writeUInt32LE(size,8);return r;};
  const app=Buffer.alloc(288);app[0]=0xe9;app.writeUInt32LE(0xabcd5432,32);app.write(version+'-'+board,48);app.write('meshable_native_probe',80);
  const images=[Buffer.from('boot'),Buffer.concat([row(1,2,0x9000,0x6000),row(1,1,0xf000,0x1000),row(0,16,0x10000,0x300000),
    row(0,17,0x310000,0x300000),row(1,0,0x610000,0x2000),Buffer.alloc(32,0xff)]),app];
  const before=Buffer.concat([row(1,2,0x9000,0x6000),row(1,1,0xf000,0x1000),row(0,0,0x10000,0x100000),Buffer.alloc(96,0xff)]);
  const parts=['bootloader.bin','partition-table.bin','meshable_native_probe.bin'].map((name,i)=>({
    offset:[0,0x8000,0x10000][i],path:base+name,bytes:images[i].length,sha256:hash('sha256',images[i]),md5:hash('md5',images[i])}));
  const data={version,builds:[{chipFamily:'ESP32-S3',parts}]};
  const calls=[],ids={},el=name=>ids[name]??=element(),checks=Array.from({length:4},element);
  el('guide-device').selectedOptions=[{textContent:board}];
  el('flash-stages').children=Array.from({length:6},element);
  // Update modes keep saved data; the other scenarios run a fresh install.
  const update=['keep','grow','stop-program','stop-boot','stop-switch','stop-layout','bad-program','bad-boot'].includes(mode);
  el('keep-data').checked=update||mode==='layout';
  const container=el('experimental-connect');
  container.dataset={board,manifest:base+'manifest.json',version};
  const registers=[];
  let reads=0,fetches=0,resolve,wrote=null;
  // What a device in use has where: the update goes beside it.
  const former=['grow','stop-layout'].includes(mode), otherBoot=former||mode.endsWith('-boot'), flash=new Map([[0x10000,app]]);
  const PROGRAM=0x310000,ROW=0x610000;
  let signed=null;  // the checksum the loader sends after a read, to be taken before the next question
  const read=data=>{assert.equal(signed,null);signed=crypto.createHash('md5').update(data).digest();return data;};
  class Transport {async disconnect(){calls.push('disconnect');}async read(){const sum=signed;signed=null;return sum;}}
  class ESPLoader {
    constructor({transport}){this.transport=transport;}
    async main(){this.chip={CHIP_NAME:mode==='chip'?'ESP32':'ESP32-S3',getPsramCap:async()=>board==='deck'?1:0};return this.chip.CHIP_NAME;}
    async getSecurityInfo(){return {flashCryptCnt:mode==='locked'?7:0,parsedFlags:{}};}
    async detectFlashSize(){return '16MB';}
    async eraseFlash(){calls.push('erase');}
    async readFlash(offset,size){
      if(offset>=ROW){calls.push(wrote?'row':'which');return read(Uint8Array.from((flash.get(offset)||Buffer.alloc(size,0xff)).subarray(0,size)));}
      calls.push('read');
      if(former&&offset===0x8000)return read(Uint8Array.from(before.subarray(0,size)));
      return read(mode==='layout'?new Uint8Array(size).fill(0xff):Uint8Array.from((offset===0x8000?images[1]:flash.get(offset)).subarray(0,size)));}
    async writeFlash(options){
      assert.equal(options.fileArray.length,1);const {address,data}=options.fileArray[0];
      calls.push('write');(wrote??=[]).push(address);
      options.reportProgress(0,3,4);
      if(mode==='lost'||address==={'stop-program':PROGRAM,'stop-boot':0,'stop-switch':ROW,'stop-layout':0x8000}[mode])throw Error('USB lost');
      flash.set(address,Buffer.from(data));
    }
    async flashMd5sum(offset,size){
      if(offset===0x9000){assert.equal(size,0x6000);calls.push('saved');return 'ab';}
      const known=parts.find(p=>p.offset===(offset===PROGRAM?0x10000:offset));assert.equal(size,known.bytes);
      if(!wrote){calls.push(offset?'table':'boot');return (offset?mode==='layout'||former:otherBoot)?'0':known.md5.toUpperCase();}
      calls.push('verify');return mode==='mismatch'||offset==={'bad-program':PROGRAM,'bad-boot':0}[mode]?'0':known.md5;}
    // The restart (v0.1.244). GPIO_STRAP bit 3 is clear when BOOT was held.
    async readReg(address){assert.equal(address,0x60004038);
      if(mode==='stubborn'&&wrote)throw Error('no answer');
      return ['recovery','vanish'].includes(mode)?0x20:0x28;}
    async writeReg(address,value,mask){
      registers.push([address-0x60008000,value,mask]);
      if(mode==='vanish'&&address===0x60008098)throw Error('The device has been lost.');}
    async after(){assert.fail('esptool-js 0.7.1 never asserts reset (espressif/esptool-js#279)');}
  }
  const port={async open(){calls.push('open');},async close(){calls.push('close');},
    async setSignals(s){assert.equal(s.dataTerminalReady,false);calls.push(s.requestToSend?'reset':'release');},
    readable:{getReader(){return {releaseLock(){},async read(){
      const chunks=['MAC: aa:bb:cc:dd:ee:ff\nMeshable display rea','dy: Pager\nPager stopped: BQ27220 not ready\n'];
      return reads<2?{value:Buffer.from(chunks[reads++])}:{done:true};
    }};}}};
  const window={...element(),isSecureContext:true};
  const ctx=vm.createContext({window,performance,TextDecoder,AbortController,AbortSignal,URLSearchParams,crypto:crypto.webcrypto,Uint8Array,
    setTimeout,clearTimeout,setInterval,clearInterval,document:{getElementById:el,querySelectorAll:()=>checks,createElement:element},
    navigator:{serial:{async requestPort(){calls.push('port');return port;}}},
    load:async()=>{if(mode==='offline')throw Error('offline');return {Transport,ESPLoader};},
    fetch:async url=>{
      fetches++;
      if(mode==='pending'&&fetches===1)await new Promise(done=>resolve=done);
      if(mode==='bad')data.version='0.1.198';
      if(mode==='changed'&&fetches===5)parts[2].sha256='a'.repeat(64);
      const image=images[parts.findIndex(p=>p.path===url)];
      return {ok:true,json:async()=>structuredClone(data),arrayBuffer:async()=>mode==='corrupt'?Buffer.from('no'):image};
    }});
  vm.runInContext(source('flash-console'),ctx);
  vm.runInContext(source('device-check'),ctx);
  vm.runInContext(source('experimental-install').replace(/import\('[^']+'\)/,'load()'),ctx);
  if(mode==='monitor'){
    const ui=window.flashConsole;
    ui.build('Compiling Pager firmware (1 of 2)','in_progress','first');
    assert.equal(el('flash-stages').children[1].className,'current');
    assert.equal(el('flash-stages').children[1].textContent,'Pass 1');
    assert.ok(el('flash-time').hidden && el('flash-progress').hidden);
    el('flash-expand').onclick();assert.equal(el('flash-log').className,'expanded');
    el('flash-expand').onclick();assert.equal(el('flash-log').className,'');
    ui.lock();ui.stage(3,'Writing',47);ui.build('Preparing build report','in_progress','public-summary');
    assert.equal(el('flash-phase').textContent,'Writing');
    assert.equal(el('flash-percent').textContent,'47%');
    ui.unlock();assert.equal(el('flash-phase').textContent,'Preparing build report');
    await el('monitor-usb').onclick();assert.deepEqual(calls,['port','open','close']);
    assert.equal(fetches,0);assert.ok(!el('flash-log').innerText.includes('aa:bb'));return;
  }
  for(const c of checks.slice(0,3)){c.checked=true;await c.change();}
  assert.equal(el('check-count').textContent,'3 of 4');
  assert.equal(fetches,0);checks[3].checked=true;
  const preparing=checks[3].change();
  if(mode==='pending'){checks[0].checked=false;await checks[0].change();resolve();}
  await preparing;
  assert.deepEqual(calls,[]);
  if(['pending','bad','corrupt','offline'].includes(mode)){assert.ok(container.hidden);return;}
  assert.ok(!container.hidden);
  // The page waits for one of the two buttons on the card.
  let ended=false,button='';
  const flashing=container.children[0].onclick().then(()=>{ended=true;});
  while(!ended){
    if(el('review-go').onclick){
      button=el('review-go').textContent;
      assert.ok(!wrote&&!calls.includes('erase'));calls.push('asked');
      el(mode==='cancel'?'review-cancel':'review-go').onclick();
    }
    await new Promise(done=>setTimeout(done,1));
  }
  await flashing;
  assert.ok(!window.flashConsole.busy && checks.every(c=>!c.checked&&!c.disabled));
  if(['chip','changed','cancel','locked'].includes(mode)){
    assert.ok(!calls.includes('erase')&&!wrote);
    assert.match(el('experimental-status').textContent,/Nothing was changed/);
    assert.equal(calls.includes('asked'),mode==='cancel');
    if(mode==='locked')assert.match(el('review-note').textContent,/unusable for good/);
    // A refusal or Cancel leaves the loader: the device goes on as it was.
    assert.equal(calls.includes('reset'),mode!=='chip');  // never registers of another chip
    return;
  }
  const facts=el('review-facts').innerText, said=el('experimental-status').textContent, log=el('flash-log').innerText;
  if(update)assert.equal(button,'Update and keep my data');
  const looked=['port','table',...(former?['read']:[]),'which','which','which','which','read','boot','asked','saved'];
  if(mode==='keep'){
    // Same layout, same bootloader: only the program goes in, beside the one
    // that runs, is checked, and then the row that starts it. The chip's
    // checksum over the saved data is the same before and after.
    assert.deepEqual(calls,[...looked,'write','verify','write','row','verify','row','verify','verify','saved','reset','release','disconnect','open','close']);
    assert.deepEqual(wrote,[PROGRAM,ROW]);
    assert.match(facts,/Stay on the device/);assert.ok(facts.includes('goes back to Meshable '+version));
    assert.match(said,/unchanged/);assert.match(said,/half a minute/);assert.ok(said.includes('goes back to Meshable '+version));
    assert.match(log,/Switch to the new version · read back, complete/);
    assert.equal(container.children.length,0);return;
  }
  if(mode==='grow'){
    // A layout from before: nothing is erased, and the new one is written last.
    assert.deepEqual(calls,[...looked,'write','verify','write','verify','write','row','write','verify','verify','verify','row','verify','saved','reset','release','disconnect','open','close']);
    assert.deepEqual(wrote,[PROGRAM,0,ROW,0x8000]);
    assert.match(facts,/second place for the program/);assert.match(said,/unchanged/);return;
  }
  if(update){
    // Stopped on the way. Unless the bootloader or the layout was open at that
    // moment, the old version still starts, and is started again.
    const open=['stop-boot','stop-layout','bad-boot'].includes(mode);
    assert.deepEqual(wrote,{'stop-program':[PROGRAM],'bad-program':[PROGRAM],'stop-boot':[PROGRAM,0],'bad-boot':[PROGRAM,0],
      'stop-switch':[PROGRAM,ROW],'stop-layout':[PROGRAM,0,ROW,0x8000]}[mode]);
    assert.match(said,mode.startsWith('bad')?/Stopped during readback verification/:/Stopped during write/);
    assert.equal(/cannot start until the installation is complete/.test(said),open);
    assert.equal(said.includes('still has Meshable '+version),!open);
    assert.match(said,/[Cc]ontacts and settings/);
    assert.equal(calls.includes('reset'),!open);
    assert.ok(el('install-outcome').hidden!==false&&!/Installed/.test(said));return;
  }
  assert.equal(button,'Erase everything and install');
  if(mode==='layout'){
    assert.deepEqual(calls.slice(0,10),['port','table','read','which','which','which','which','read','asked','erase']);
    assert.match(facts,/divided differently/);assert.deepEqual(wrote,parts.map(p=>p.offset));return;
  }
  assert.ok(calls.indexOf('asked')<calls.indexOf('erase'));assert.deepEqual(wrote,mode==='lost'?[0]:parts.map(p=>p.offset));
  assert.match(el('flash-log').innerText,/75%/);
  if(['lost','mismatch'].includes(mode)){assert.ok(!calls.includes('reset')&&!registers.length);return;}
  if(['recovery','vanish'].includes(mode)){
    // Put into download mode by hand: only the watchdog restarts the whole chip.
    assert.deepEqual(registers,[[0x12C,0,1],[0xB0,0x50D83AA1,undefined],[0x9C,2000,undefined],
      [0x98,0xD0000102,undefined],...(mode==='vanish'?[]:[[0xB0,0,undefined]])]);
    assert.ok(!calls.includes('reset'));assert.match(el('flash-log').innerText,/Meshable display ready/);return;
  }
  assert.deepEqual(registers,[[0x12C,0,1]]);  // and the reset line even when the chip stops answering
  assert.deepEqual(calls,['port','table','which','which','which','which','read','asked','erase','write','write','write','verify','verify','verify','reset','release','disconnect','open','close']);
  assert.match(el('flash-log').innerText,/Meshable display ready/);
  assert.match(el('flash-phase').textContent,/fault/);
  // The outcome prompt links pre-filled GitHub reports for this device and version.
  assert.ok(!el('install-outcome').hidden);
  const started=new URL(el('report-started').href);
  assert.equal(started.searchParams.get('template'),'device-report.yml');
  assert.equal(started.searchParams.get('device'),board);
  assert.equal(started.searchParams.get('firmware'),version);
  assert.equal(started.searchParams.get('result'),'Started and works');
  assert.equal(new URL(el('report-failed').href).searchParams.get('result'),'Did not start');
  assert.ok(!/boot unconfirmed|device has been lost/i.test(el('flash-log').innerText));
  window.pageshow({persisted:true});assert.ok(container.hidden);
}
// After the reset the ESP32-S3 USB port disappears ("The device has been lost")
// and returns as a new authorized port: reconnect and keep reading, without
// reporting a failed install.
async function reconnect(){
  const ids={},el=name=>ids[name]??=element(),calls=[];
  el('guide-device').selectedOptions=[{textContent:'pager'}];
  el('flash-stages').children=Array.from({length:6},element);
  const info={usbVendorId:0x303a,usbProductId:0x1001};
  const lost={getInfo:()=>info,async open(){calls.push('open-old');},async close(){calls.push('close-old');},
    readable:{getReader(){return {releaseLock(){},async read(){throw Object.assign(Error('The device has been lost.'),{name:'NetworkError'});}};}}};
  let served=false;
  const fresh={getInfo:()=>info,async open(){calls.push('open-new');},async close(){calls.push('close-new');},
    readable:{getReader(){return {releaseLock(){},async read(){if(served)return {done:true};served=true;
      return {value:Buffer.from('Meshable display ready: Pager\n')};}};}}};
  let resets=0;
  const window={...element(),isSecureContext:true};
  const ctx=vm.createContext({window,performance,TextDecoder,URLSearchParams,setTimeout,clearTimeout,setInterval,clearInterval,
    document:{getElementById:el,querySelectorAll:()=>[],createElement:element},
    navigator:{serial:{async requestPort(){return lost;},async getPorts(){return resets?[fresh]:[lost];},
      addEventListener(){},removeEventListener(){}}}});
  vm.runInContext(source('flash-console'),ctx);
  const ui=window.flashConsole;ui.lock();
  await ui.restartAndWatch(lost,async()=>{resets++;});
  ui.unlock();
  assert.deepEqual(calls,['open-new','close-new']);
  assert.match(el('flash-log').innerText,/Meshable display ready/);
  assert.match(el('flash-phase').textContent,/display ready/);
  // Old port that errors on read: reconnects to the new one.
  const ids2={},el2=name=>ids2[name]??=element(),calls2=[];
  el2('guide-device').selectedOptions=[{textContent:'pager'}];
  el2('flash-stages').children=Array.from({length:6},element);
  let listed=[lost];served=false;
  const lost2={...lost,async open(){calls2.push('open-old');},async close(){calls2.push('close-old');}};
  const fresh2={...fresh,async open(){calls2.push('open-new');},async close(){calls2.push('close-new');}};
  listed=[lost2];
  const window2={...element(),isSecureContext:true};
  const ctx2=vm.createContext({window:window2,performance,TextDecoder,URLSearchParams,setTimeout,clearTimeout,setInterval,clearInterval,
    document:{getElementById:el2,querySelectorAll:()=>[],createElement:element},
    navigator:{serial:{async getPorts(){return listed;},addEventListener(){},removeEventListener(){}}}});
  vm.runInContext(source('flash-console'),ctx2);
  const ui2=window2.flashConsole;ui2.lock();
  const watching=ui2.listen(lost2,true);
  setTimeout(()=>{listed=[fresh2];},50);
  await watching;ui2.unlock();
  assert.deepEqual(calls2,['open-old','close-old','open-new','close-new']);
  assert.match(el2('flash-log').innerText,/disconnected while the device restarted/);
  assert.match(el2('flash-log').innerText,/USB reconnected/);
  assert.ok(!/device has been lost/i.test(el2('flash-log').innerText));
}
// v0.1.245: restarts the device makes by itself. Each entry of `lives` is what
// one connection prints before its port goes away; null: it never comes back.
async function restarts(lives,{afterWrite=true,stop,version}={}){
  const ids={},el=name=>ids[name]??=element(),phases=[];
  el('guide-device').selectedOptions=[{textContent:'pager'}];
  el('flash-stages').children=Array.from({length:6},element);
  let life=0,now=0;
  const port=()=>({getInfo:()=>({usbVendorId:0x303a,usbProductId:0x1001}),async open(){},async close(){phases.push(el('flash-phase').textContent);},
    readable:{getReader(){let sent=false;return {releaseLock(){},async cancel(){},async read(){
      if(!sent){sent=true;return {value:Buffer.from(lives[life]??'')};}
      life++;throw Error('The device has been lost.');}};}}});
  const window={...element(),isSecureContext:true};
  const ctx=vm.createContext({window,performance,TextDecoder,clearTimeout,setInterval,clearInterval,
    setTimeout:(fn,ms)=>{now+=ms;if(stop&&now>stop)el('monitor-usb').onclick();setImmediate(fn);},
    document:{getElementById:el,querySelectorAll:()=>[],createElement:element},
    navigator:{serial:{async requestPort(){return port();},async getPorts(){return life<lives.length&&lives[life]!==null?[port()]:[];},addEventListener(){},removeEventListener(){}}}});
  ctx.clockNow=()=>now;vm.runInContext('Date.now=()=>clockNow()',ctx);
  vm.runInContext(source('flash-console'),ctx);
  const ui=window.flashConsole;
  if(version){ui.lock();await ui.restartAndWatch(port(),async()=>{},version);ui.unlock();}
  else if(afterWrite){ui.lock();await ui.listen(port(),true);ui.unlock();}else await el('monitor-usb').onclick();
  assert.ok(!ui.busy);
  return {log:el('flash-log').innerText,phase:el('flash-phase').textContent,phases,button:el('monitor-usb').textContent};
}
const booted=(reason,ready=true)=>`I (300) meshable: Start reason: ${reason}\n${ready?'I (900) meshable: Meshable display ready: Pager\n':''}`;
const times=(text,words)=>text.split(words).length-1;
// v0.1.257: whether the device keeps the new version. The installation itself
// is over by then; the line comes 15 s after the first screen.
async function trials(){
  const on=(...programs)=>programs.map(p=>'I (400) meshable: Program: '+p+'\n').join('');
  let r=await restarts([booted('power on or RST button')+on('0.1.257 on trial, start 1 of 3','0.1.257 runs well and is kept')]);
  assert.match(r.phases[0],/keeps the new version/);assert.ok(!/HELP/.test(r.log));
  r=await restarts([booted('a program fault',false)+on('0.1.257 on trial, start 3 of 3'),
    'I (300) meshable: Start reason: a program fault\n'+on('0.1.257 did not run well. Back on 0.1.256.')+'I (900) meshable: Meshable display ready: Pager\n',null]);
  assert.match(r.phases[1],/Back on the old version/);assert.equal(times(r.log,'HELP   The new version did not run well'),1);
  assert.ok(!/charge the battery/.test(r.log.split('The new version did not')[1]));
  r=await restarts([on('The update did not start. Back on 0.1.256.')+booted('power on or RST button'),null]);
  assert.match(r.phases[0],/Back on the old version/);
  // An old version from before v0.1.257 only says which one it is, once.
  const report=v=>`I (22000) meshable: Check: Meshable ${v} on a T-LoRa Pager, running for 22 s\n`;
  r=await restarts([booted('power on or RST button')+report('0.1.255')+report('0.1.255'),null],{version:'0.1.257'});
  assert.match(r.phases[0],/Back on the old version/);assert.equal(times(r.log,'HELP'),1);
  for(const options of [{version:'0.1.255'},{}]){  // the version just installed, or no installation at all
    r=await restarts([booted('power on or RST button')+report('0.1.255'),null],options);
    assert.match(r.phases[0],/display ready/);assert.ok(!/HELP/.test(r.log));
  }
  // Every start names its version; that alone is nothing to talk about.
  r=await restarts([on('0.1.257')+booted('power on or RST button'),null]);
  assert.match(r.phases[0],/display ready/);assert.ok(!/HELP/.test(r.log));
}
async function restarting(){
  const dip='the supply voltage dropped too low (brownout), while the LoRa radio started, 5 s after start, ';
  // The owner's log: ready, then gone. The reason comes with the next start.
  let r=await restarts([booted('power on or RST button'),booted(dip+'1 in a row'),null]);
  assert.equal(times(r.log,'had started: it restarted, lost power or was unplugged'),2);
  assert.ok(!/This is normal/.test(r.log));
  assert.equal(times(r.log,'charge the battery'),1);assert.match(r.log,/1 in a row/);
  assert.match(r.phases[1],/Running again after a restart/);
  assert.match(r.phase,/disconnected after it had started/);assert.match(r.log,/USB did not reconnect by itself/);
  // The restart that follows an install is still called normal; once.
  r=await restarts(['ESP-ROM:esp32s3\n',booted('power on or RST button'),null]);
  assert.equal(times(r.log,'This is normal'),1);assert.ok(!/HELP/.test(r.log));
  // A loop that never reaches the screen ends by itself, with advice.
  r=await restarts(Array(20).fill(booted('a program fault, while starting, 2 s after start, 3 in a row',false)));
  assert.equal(times(r.log,'Start reason'),7);assert.match(r.log,/Stopped after 7 disconnections/);
  assert.equal(times(r.log,'HELP'),1);assert.match(r.phase,/keeps disconnecting/);
  // Pressing RST once while monitoring is nothing to warn about; a reason
  // from the firmware that needs no attention is not marked either.
  r=await restarts([booted('power on or RST button'),booted('power on or RST button'),null],{afterWrite:false});
  assert.equal(times(r.log,'display ready'),2);assert.equal(times(r.log,'HELP'),1);  // twice gone: advice
  r=await restarts([booted('power on or RST button'),null],{afterWrite:false});
  assert.ok(!/HELP/.test(r.log));assert.equal(r.button,'Monitor USB');
  // Stop works while waiting for the port to return.
  r=await restarts([booted('power on or RST button'),null],{afterWrite:false,stop:3000});
  assert.match(r.log,/Monitor stopped/);assert.ok(!/did not reconnect/.test(r.log));
}
(async()=>{
  const modes=['monitor','grow','pending','bad','corrupt','offline','chip','changed','cancel','lost','mismatch','success','recovery','vanish','stubborn','keep','stop-program','stop-boot','stop-switch','stop-layout','bad-program','bad-boot','layout','locked'];
  for(const board of ['pager','deck'])for(const mode of modes)await run(board,mode);
  await reconnect();
  await restarting();
  await trials();
  console.log(2*modes.length+' console and flash scenarios (fresh install and keep-data update) plus restart reconnection, repeated restarts and versions on trial passed with USB doubles.');
})().catch(e=>{console.error(e);process.exitCode=1;});
