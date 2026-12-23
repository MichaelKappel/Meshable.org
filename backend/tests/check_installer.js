// Dependency-free tests of actual installer script with a minimal DOM double.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const script = fs.readFileSync(path.join(__dirname, '../app/static/installer.js'), 'utf8');
// The website's version, read from its one constant (kept equal to CMakeLists.txt).
const VERSION = fs.readFileSync(path.join(__dirname, '../app/interfaces/http.py'), 'utf8')
  .match(/^SOURCE_VERSION = "([0-9.]+)"$/m)[1];
const target = 'lilygo-tlora-pager-lr1121';
const valid = {releases:[], flashing_enabled:false};
function response(data=valid, ok=true) { return {ok, json:async()=>data}; }
async function run(secure, serial) {
  const ids = ['device','variant','firmware-version','risk','risk-status','cancel-review','backup','recovery','cable','secure','serial','device-status','prep-progress','prep-status','selected-target','release-status','refresh-releases','open-available-installer','firmware-recovery','automatic-build-status','build-started','build-elapsed'];
  const elements = Object.fromEntries(ids.map(id => [id, {value:'',checked:false,disabled:false,textContent:'', focus() { this.focused = true; }, addEventListener(event, callback) { this[event] = callback; }}]));
  const navigator = serial ? {serial: {requestPort() { throw Error('Serial permission requested'); },getPorts() { throw Error('Serial ports accessed'); }}} : {};
  const pending=[]; let automatic=0, other=0, state=null, poll;
  const navigation=[];
  const location={pathname:'/install',search:'',replace(url){navigation.push(url);}};
  const fetch = (url, options) => {
    if(url==='/api/v1/firmware-build'){
      assert.equal(options.method,'GET');return Promise.resolve(response({stage:'second',state:state||(automatic?'in_progress':'not_started'),started_at_ms:automatic?1000:null,ended_at_ms:null,server_time_ms:2000,version:VERSION}));
    }
    // v0.1.235: once the Pager build is ready, the page asks once for the T-Deck build.
    if(url==='/api/v1/firmware-build?device=deck'){
      assert.equal(options.method,'GET');return Promise.resolve(response({state:other?'in_progress':'not_started',server_time_ms:2000,version:VERSION}));
    }
    if(url==='/api/v1/ensure-firmware?device=deck'){
      other++;assert.equal(options.method,'POST');assert.equal(options.body,'current');
      return Promise.resolve(response({state:'requested'}));
    }
    if(url==='/api/v1/ensure-firmware'){
      automatic++;assert.equal(options.method,'POST');assert.equal(options.headers['X-Meshable-Build'],'current-v1');assert.equal(options.body,'current');
      return Promise.resolve(response({state:'requested'}));
    }
    assert.equal(url,'/api/v1/releases'); assert.equal(options.cache,'no-store'); assert.equal(options.redirect,'error');
    return new Promise((resolve,reject)=>pending.push({resolve,reject,signal:options.signal}));
  };
  const lifecycle = {};
  vm.runInNewContext(script, {document:{getElementById:id=>elements[id]},window:{location,isSecureContext:secure,addEventListener(name,fn){lifecycle[name]=fn;}},navigator,fetch,AbortController,setTimeout,clearTimeout,setInterval(fn,ms){if(ms===10000)poll=fn;}});
  const e=elements, flush=()=>new Promise(resolve=>setImmediate(resolve));
  await flush();assert.equal(automatic,secure?1:0);
  assert.equal(e.secure.textContent, secure?'Yes':'No — HTTPS required');
  assert.equal(e.serial.textContent, serial?'Exposed (not permission)':'Not exposed');
  assert.equal(e['prep-progress'].value,0); assert.equal(e.variant.disabled,true); assert.equal(pending.length,0);
  e.device.value=target; e.device.change();
  assert.equal(e.variant.disabled,false); assert.match(e['release-status'].textContent,/Checking/);
  pending.shift().resolve(response()); await flush();
  assert.match(e['release-status'].textContent,/No published Meshable firmware/);
  assert.equal(e['selected-target'].textContent,'T-LoRa Pager LR1121');
  assert.equal(e['firmware-recovery'].hidden,false);
  e['refresh-releases'].click();
  pending.shift().resolve(response({flashing_enabled:true,releases:[{device:target,version:VERSION,channel:'experimental',manifest:'/api/v1/experimental/'+'a'.repeat(64)+'/manifest.json'}]})); await flush();
  assert.equal(e['open-available-installer'].hidden,false);
  assert.equal(e['firmware-recovery'].hidden,true);
  assert.match(e['release-status'].textContent,/now available/);
  e['refresh-releases'].click(); pending.shift().resolve(response()); await flush();
  assert.equal(e['open-available-installer'].hidden,true);
  assert.equal(e['firmware-recovery'].hidden,false);
  function prepare() {
    for (const id of ['variant','backup','recovery','cable']) {
      assert.equal(e.risk.disabled,true);
      assert.equal(e[id].disabled,false);
      e[id].checked=true; e[id].change();
    }
    assert.equal(e.risk.disabled,false);
  }
  function acknowledge() {
    assert.equal(e.risk.disabled,false);
    e.risk.checked=true; e.risk.change();
    assert.equal(e['prep-progress'].value,6);
    assert.match(e['risk-status'].textContent,/Draft reviewed/);
    assert.match(e['prep-status'].textContent,/Installation remains locked/);
  }
  prepare();
  assert.equal(e['prep-progress'].value,5); assert.match(e['prep-status'].textContent,/Installation remains locked/);
  acknowledge();
  e.backup.checked=false; e.backup.change();
  assert.equal(e.risk.checked,false); assert.equal(e.risk.disabled,true);
  e.backup.checked=true; e.backup.change(); acknowledge();
  e['firmware-version'].change();
  assert.equal(e.risk.checked,false); assert.equal(e.variant.checked,false);
  prepare(); acknowledge();
  lifecycle.pagehide(); lifecycle.pageshow({persisted:true});
  assert.equal(e.risk.checked,false); assert.equal(e.backup.checked,false);
  pending.shift().resolve(response()); await flush();
  prepare(); acknowledge();
  e['refresh-releases'].click();
  assert.equal(e.risk.checked,false); assert.equal(e.risk.disabled,true);
  pending.shift().reject(Error('network')); await flush();
  assert.match(e['release-status'].textContent,/Could not verify/);
  for(const invalid of [{releases:[],flashing_enabled:true},{releases:[{}],flashing_enabled:false},null]) {
    e['refresh-releases'].click(); pending.shift().resolve(response(invalid)); await flush();
    assert.match(e['release-status'].textContent,/Could not verify/);
    assert.equal(e.risk.disabled,true);
  }
  e['refresh-releases'].click(); pending.shift().resolve(response(valid,false)); await flush();
  assert.match(e['release-status'].textContent,/Could not verify/);
  e['refresh-releases'].click(); const stale=pending.shift();
  e.device.value='other'; e.device.change(); assert.equal(stale.signal.aborted,true);
  stale.resolve(response()); await flush();
  assert.equal(e.variant.checked,false); assert.equal(e.variant.disabled,true);
  assert.equal(e['prep-progress'].value,0);
  assert.match(e['device-status'].textContent,/Not a supported target/);
  assert.match(e['release-status'].textContent,/No compatible releases/);
  assert.equal(e['selected-target'].textContent,'Unsupported');
  e.device.value=target; e.device.change();
  pending.shift().resolve(response()); await flush();
  assert.match(e['release-status'].textContent,/No published Meshable firmware/);
  prepare(); acknowledge(); e['cancel-review'].click();
  assert.equal(e.device.value,''); assert.equal(e.device.focused,true);
  for (const id of ['variant','backup','recovery','cable','risk']) {
    assert.equal(e[id].checked,false); assert.equal(e[id].disabled,true);
  }
  assert.equal(e['prep-progress'].value,0); assert.equal(pending.length,0);assert.equal(automatic,secure?1:0);
  if(secure){
    await poll();assert.match(e['automatic-build-status'].textContent,/Compiling Pager firmware again .2 of 2/);
    state='available';await poll();await poll();
    assert.deepEqual(navigation,['/install?ready='+VERSION]);
    location.search='?ready='+VERSION;state='failed';await poll();
    assert.equal(e['open-available-installer'].hidden,true);
    state='available';await poll();assert.equal(navigation.length,1);
    assert.equal(automatic,1);
    await flush();await flush();assert.equal(other,1);  // the other device, once
    await poll();await flush();assert.equal(other,1);
  }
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
  vm.runInNewContext(script,{document:{getElementById:n=>['device','release-status'].includes(n)?null:byId(n)},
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
  assert.deepEqual(nav,['/install?device=deck&ready=1']);
  state='failed';await intervals[10000]();
  assert.ok(byId('build-help').open);
  assert.ok(byId('open-available-installer').hidden);
}
(async()=>{await deckPanel();await home();await run(true,true);await run(false,false);console.log('Installer checks passed: draft waiver reset and cancellation, two browser capability scenarios, locked API, network/HTTP failures, unexpected states, stale request cancellation and retry.');})().catch(err=>{console.error(err);process.exitCode=1;});
