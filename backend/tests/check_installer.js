// Dependency-free tests of actual installer script with a minimal DOM double.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const script = fs.readFileSync(path.join(__dirname, '../app/static/installer.js'), 'utf8');
// The website's version, read from its one constant (kept equal to CMakeLists.txt).
const VERSION = fs.readFileSync(path.join(__dirname, '../app/interfaces/http.py'), 'utf8')
  .match(/^SOURCE_VERSION = "([0-9.]+)"$/m)[1];
function response(data, ok=true) { return {ok, json:async()=>data}; }
// The page of one device while its firmware is built, and once it is there.
async function run(secure, {device='pager', board='pager', opens}) {
  const ids=['automatic-build-status','build-started','build-elapsed','open-available-installer','firmware-recovery'];
  const e=Object.fromEntries(ids.map(id=>[id,{textContent:'',dataset:{},hidden:false}]));
  Object.assign(e['automatic-build-status'].dataset,{board,device});
  e['open-available-installer'].hidden=true;
  // Looking for a device is the installer's part, never this script's.
  const navigator={serial:{requestPort(){throw Error('Serial permission requested');},getPorts(){throw Error('Serial ports accessed');}}};
  const own=board==='deck'?'?device=deck':'', others=board==='deck'?'':'?device=deck';
  const navigation=[], location={pathname:'/install',search:'',replace(url){navigation.push(url);}};
  let mine=0, other=0, state=null, poll;
  const fetch=async(url,options)=>{
    assert.equal(options.redirect,'error');assert.equal(options.cache,'no-store');
    if(url==='/api/v1/firmware-build'+own)
      return response({stage:'second',state:state||(mine?'in_progress':'not_started'),started_at_ms:mine?1000:null,ended_at_ms:null,server_time_ms:2000,version:VERSION});
    // v0.1.235: once this build is ready, the page asks once for the other device's.
    if(url==='/api/v1/firmware-build'+others)
      return response({state:other?'in_progress':'not_started',started_at_ms:other?1:null,server_time_ms:2000,version:VERSION});
    assert.equal(options.method,'POST');assert.equal(options.body,'current');assert.equal(options.headers['X-Meshable-Build'],'current-v1');
    if(url==='/api/v1/ensure-firmware'+own){mine++;return response({state:'requested'});}
    assert.equal(url,'/api/v1/ensure-firmware'+others);other++;return response({state:'requested'});
  };
  vm.runInNewContext(script,{document:{getElementById:id=>e[id]||null},window:{location,isSecureContext:secure},navigator,fetch,AbortController,setTimeout,clearTimeout,setInterval(fn,ms){if(ms===10000)poll=fn;}});
  const flush=()=>new Promise(resolve=>setImmediate(resolve));
  await flush();await flush();
  assert.equal(mine,secure?1:0);
  if(!secure){assert.equal(poll,undefined);return;}
  await poll();
  assert.match(e['automatic-build-status'].textContent,/again .2 of 2/);
  assert.equal(e['open-available-installer'].hidden,true);assert.deepEqual(navigation,[]);
  state='available';await poll();await poll();
  assert.deepEqual(navigation,[opens]);  // once
  assert.equal(e['open-available-installer'].hidden,false);
  location.search='?ready='+VERSION;state='failed';await poll();
  assert.equal(e['open-available-installer'].hidden,true);
  assert.equal(e['firmware-recovery'].hidden,false);
  state='available';await poll();await flush();
  assert.equal(navigation.length,1);assert.equal(mine,1);assert.equal(other,1);
  await poll();await flush();assert.equal(other,1);
}
async function home() {
  const label={textContent:''}, started={textContent:''}, elapsed={textContent:''};
  const els={'automatic-build-status':label,'build-started':started,'build-elapsed':elapsed};
  let calls=0, post=0, now=0, state='in_progress', reason=null;const intervals={};
  vm.runInNewContext(script,{document:{getElementById:id=>els[id]||null},window:{isSecureContext:true},
    performance:{now:()=>now},AbortController,setTimeout,clearTimeout,setInterval(fn,ms){intervals[ms]=fn;},
    fetch:async(url,options)=>{
      if(url==='/api/v1/ensure-firmware'){post++;return response({state:'requested'});}
      calls++;assert.equal(url,'/api/v1/firmware-build');assert.equal(options.method,'GET');
      return response({state,reason,version:VERSION,started_at_ms:1000,server_time_ms:5000,ended_at_ms:state==='in_progress'?null:6000});
    }});
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(calls,1);assert.equal(post,0);assert.match(label.textContent,/Build in progress/);
  assert.match(started.textContent,/Started:/);assert.equal(elapsed.textContent,'Elapsed: 00:00:04');
  now=1000;intervals[1000]();assert.equal(elapsed.textContent,'Elapsed: 00:00:05');
  now=2000;intervals[1000]();assert.equal(elapsed.textContent,'Elapsed: 00:00:06');
  assert.equal(calls,1);
  state='available';await intervals[10000]();assert.equal(calls,2);assert.equal(post,0);
  assert.match(label.textContent,/Firmware is available/);assert.equal(elapsed.textContent,'Elapsed: 00:00:05');
  now=100000;intervals[1000]();assert.equal(elapsed.textContent,'Elapsed: 00:00:05');
  state='built_not_installable';reason='runtime_not_eligible';await intervals[10000]();
  assert.match(label.textContent,/not an eligible experimental Pager runtime/);
  reason='release_verification_failed';await intervals[10000]();
  assert.match(label.textContent,/could not pass installer verification/);
  reason='no_verified_candidate';await intervals[10000]();
  assert.match(label.textContent,/without a verified firmware candidate/);
  reason='arbitrary private details';await intervals[10000]();
  assert.match(label.textContent,/No installable firmware/);
  assert.equal(post,0);
}
async function deckPanel(){
  const ids={}, intervals={},nav=[],updates=[];
  const byId=name=>ids[name]??={dataset:{},hidden:true};
  byId('automatic-build-status').dataset.board='deck';
  let state='in_progress',now=0;
  vm.runInNewContext(script,{document:{getElementById:byId},
    window:{isSecureContext:true,location:{search:'?device=deck',pathname:'/install',replace:url=>nav.push(url)},
      flashConsole:{busy:false,build:(...args)=>updates.push(args)}},
    performance:{now:()=>now},AbortController,setTimeout,clearTimeout,setInterval(fn,ms){intervals[ms]=fn;},
    fetch:async url=>{
      if(url==='/api/v1/firmware-build')return response({state:'available',version:VERSION,server_time_ms:86000});  // the Pager's, already built
      assert.equal(url,'/api/v1/firmware-build?device=deck');
      if(state==='offline')throw Error();
      return response({state,stage:'first',version:VERSION,started_at_ms:1000,server_time_ms:86000,ended_at_ms:90000});
    }});
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(byId('build-clock').hidden,false);
  assert.equal(byId('build-elapsed').textContent,'00:01:25');
  assert.equal(byId('build-version').textContent,'v'+VERSION);
  assert.equal(updates.at(-1)[0],'Compiling T-Deck Plus firmware (1 of 2)');
  now=1000;intervals[1000]();assert.equal(byId('build-elapsed').textContent,'00:01:26');
  state='offline';await intervals[10000]();now=2000;intervals[1000]();
  assert.equal(byId('build-elapsed').textContent,'00:01:26');
  assert.equal(byId('build-panel').dataset.state,'offline');
  state='available';await intervals[10000]();
  assert.deepEqual(nav,['/install?device=deck&ready='+VERSION]);
  state='failed';await intervals[10000]();
  assert.ok(byId('build-help').open);
  assert.ok(byId('open-available-installer').hidden);
}
(async()=>{
  await deckPanel();await home();
  await run(true,{opens:'/install?ready='+VERSION});
  await run(true,{device:'pager-sx1262',opens:'/install?device=pager-sx1262&ready='+VERSION});
  await run(true,{device:'deck-868',board:'deck',opens:'/install?device=deck-868&ready='+VERSION});
  await run(false,{});
  console.log('Installer checks passed: one build request, progress, reasons, one opening per device version, the other device once, nothing without HTTPS');
})().catch(error=>{console.error(error);process.exit(1);});
