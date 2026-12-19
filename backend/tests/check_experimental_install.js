// Run the shipped controllers against fake USB, network and a tiny DOM.
const assert=require('node:assert/strict'), vm=require('node:vm'), fs=require('node:fs');
const crypto=require('node:crypto');
const source=name=>fs.readFileSync(__dirname+'/../app/static/'+name+'.js','utf8');
function element(){
  return {children:[],dataset:{},textContent:'',append(...items){this.children.push(...items);},
    replaceChildren(){this.children=[];},addEventListener(name,fn){this[name]=fn;},
    setAttribute(k,v){this[k]=v;},removeAttribute(k){delete this[k];},closest(){return this;},scrollIntoView(){},
    get innerText(){return this.textContent+this.children.map(x=>typeof x==='string'?x:x.innerText).join('');}};
}
async function run(board,mode){
  const version='0.1.211', base='/api/v1/experimental/'+(board==='deck'?'deck/':'')+'a'.repeat(64)+'/';
  const bytes=Buffer.from('test'),hash=algo=>crypto.createHash(algo).update(bytes).digest('hex');
  const parts=['bootloader.bin','partition-table.bin','meshable_native_probe.bin'].map((name,i)=>({
    offset:i*32768,path:base+name,bytes:4,sha256:hash('sha256'),md5:hash('md5')}));
  const data={version,builds:[{chipFamily:'ESP32-S3',parts}]};
  const calls=[],ids={},el=name=>ids[name]??=element(),checks=Array.from({length:4},element);
  el('guide-device').selectedOptions=[{textContent:board}];
  el('flash-stages').children=Array.from({length:6},element);
  const container=el('experimental-connect');
  container.dataset={board,manifest:base+'manifest.json',version};
  let reads=0,fetches=0,resolve;
  class Transport {async disconnect(){calls.push('disconnect');}}
  class ESPLoader {
    async main(){this.chip={CHIP_NAME:mode==='chip'?'ESP32':'ESP32-S3'};return this.chip.CHIP_NAME;}
    async eraseFlash(){calls.push('erase');}
    async writeFlash(options){
      calls.push('write');assert.equal(options.fileArray.length,3);
      options.fileArray.forEach((f,i)=>{assert.equal(f.address,parts[i].offset);options.reportProgress(i,3,4);});
      if(mode==='lost')throw Error('USB lost');
    }
    async flashMd5sum(offset,size){calls.push('verify');assert.equal(size,4);return mode==='mismatch'?'0':hash('md5');}
    async after(mode){calls.push(mode);}
  }
  const port={async open(){calls.push('open');},async close(){calls.push('close');},
    readable:{getReader(){return {releaseLock(){},async read(){
      const chunks=['MAC: aa:bb:cc:dd:ee:ff\nMeshable display rea','dy: Pager\nPager stopped: BQ27220 not ready\n'];
      return reads<2?{value:Buffer.from(chunks[reads++])}:{done:true};
    }};}}};
  const window={...element(),isSecureContext:true,confirm(){calls.push('confirm');return mode!=='cancel';}};
  const ctx=vm.createContext({window,performance,TextDecoder,AbortController,AbortSignal,crypto:crypto.webcrypto,Uint8Array,
    setTimeout,clearTimeout,setInterval,clearInterval,document:{getElementById:el,querySelectorAll:()=>checks,createElement:element},
    navigator:{serial:{async requestPort(){calls.push('port');return port;}}},
    load:async()=>{if(mode==='offline')throw Error('offline');return {Transport,ESPLoader};},
    fetch:async url=>{
      fetches++;
      if(mode==='pending'&&fetches===1)await new Promise(done=>resolve=done);
      if(mode==='bad')data.version='0.1.198';
      if(mode==='changed'&&fetches===5)parts[2].sha256='a'.repeat(64);
      return {ok:true,json:async()=>structuredClone(data),arrayBuffer:async()=>mode==='corrupt'?Buffer.from('no'):bytes};
    }});
  vm.runInContext(source('flash-console'),ctx);
  vm.runInContext(source('experimental-install').replace(/import\('[^']+'\)/,'load()'),ctx);
  if(mode==='monitor'){
    const ui=window.flashConsole;
    ui.build('Compiling firmware (1 of 2)','in_progress','first');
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
  await container.children[0].onclick();
  assert.ok(!window.flashConsole.busy && checks.every(c=>!c.checked&&!c.disabled));
  if(['chip','changed','cancel'].includes(mode)){assert.ok(!calls.includes('erase'));return;}
  assert.ok(calls.indexOf('confirm')<calls.indexOf('erase'));
  assert.match(el('flash-log').innerText,/75%/);
  if(['lost','mismatch'].includes(mode)){assert.ok(!calls.includes('hard_reset'));return;}
  assert.deepEqual(calls,['port','confirm','erase','write','verify','verify','verify','hard_reset','disconnect','open','close']);
  assert.match(el('flash-log').innerText,/Meshable display ready/);
  assert.match(el('flash-phase').textContent,/fault/);
  window.pageshow({persisted:true});assert.ok(container.hidden);
}
(async()=>{
  for(const board of ['pager','deck'])for(const mode of ['monitor','pending','bad','corrupt','offline','chip','changed','cancel','lost','mismatch','success'])await run(board,mode);
  console.log('22 console and flash scenarios passed with USB doubles.');
})().catch(e=>{console.error(e);process.exitCode=1;});
