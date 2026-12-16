// Dependency-free tests of actual installer script with a minimal DOM double.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const script = fs.readFileSync(path.join(__dirname, '../app/static/installer.js'), 'utf8');
const target = 'lilygo-tlora-pager-lr1121';
const valid = {releases:[], flashing_enabled:false};
function response(data=valid, ok=true) { return {ok, json:async()=>data}; }
async function run(secure, serial) {
  const ids = ['device','variant','firmware-version','risk','risk-status','cancel-review','backup','recovery','cable','secure','serial','device-status','prep-progress','prep-status','selected-target','release-status','refresh-releases'];
  const elements = Object.fromEntries(ids.map(id => [id, {value:'',checked:false,disabled:false,textContent:'', focus() { this.focused = true; }, addEventListener(event, callback) { this[event] = callback; }}]));
  const navigator = serial ? {serial: {requestPort() { throw Error('Serial permission requested'); },getPorts() { throw Error('Serial ports accessed'); }}} : {};
  const pending=[];
  const fetch = (url, options) => {
    assert.equal(url,'/api/v1/releases'); assert.equal(options.cache,'no-store'); assert.equal(options.redirect,'error');
    return new Promise((resolve,reject)=>pending.push({resolve,reject,signal:options.signal}));
  };
  const lifecycle = {};
  vm.runInNewContext(script, {document:{getElementById:id=>elements[id]},window:{isSecureContext:secure,addEventListener(name,fn){lifecycle[name]=fn;}},navigator,fetch,AbortController,setTimeout,clearTimeout});
  const e=elements, flush=()=>new Promise(resolve=>setImmediate(resolve));
  assert.equal(e.secure.textContent, secure?'Yes':'No — HTTPS required');
  assert.equal(e.serial.textContent, serial?'Exposed (not permission)':'Not exposed');
  assert.equal(e['prep-progress'].value,0); assert.equal(e.variant.disabled,true); assert.equal(pending.length,0);
  e.device.value=target; e.device.change();
  assert.equal(e.variant.disabled,false); assert.match(e['release-status'].textContent,/Checking/);
  pending.shift().resolve(response()); await flush();
  assert.match(e['release-status'].textContent,/No published Meshable firmware/);
  assert.equal(e['selected-target'].textContent,'T-LoRa Pager LR1121');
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
  assert.equal(e['prep-progress'].value,0); assert.equal(pending.length,0);
}
(async()=>{await run(true,true);await run(false,false);console.log('Installer checks passed: draft waiver reset and cancellation, two browser capability scenarios, locked API, network/HTTP failures, unexpected states, stale request cancellation and retry.');})().catch(err=>{console.error(err);process.exitCode=1;});
