'use strict';
// The tracker page's check over the cable (v0.1.265), with a tracker that is played:
// its report arrives in pieces, an old one stays silent, the cable is pulled, and
// the update drive is one opening at 1200 baud.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const script = fs.readFileSync(path.join(__dirname, '../app/static/tracker-check.js'), 'utf8');
const wait = () => new Promise(done => setImmediate(done));

function page({says = [], denied = false, serial = true} = {}) {
  const nodes = {'cable-note': {textContent: ''}, 'cable-check': {disabled: true}, 'cable-drive': {disabled: true}};
  const seen = {opened: [], closed: 0, wrote: '', filters: null, taken: [], timers: []};
  const pieces = says.map(x => Buffer.from(x));
  let pulled = null;
  const port = {
    async open({baudRate}) { seen.opened.push(baudRate); },
    async close() { seen.closed++; },
    readable: {getReader: () => ({
      read: () => pieces.length ? Promise.resolve({value: pieces.shift(), done: false}) : new Promise((_, gone) => { pulled = gone; }),
      async cancel() {}})},
    writable: {getWriter: () => ({async write(b) { seen.wrote += Buffer.from(b); }, releaseLock() {}})},
  };
  const navigator = serial ? {serial: {addEventListener() {}, async requestPort(how) {
    seen.filters = how.filters;
    if (denied) throw Object.assign(new Error('no'), {name: 'NotFoundError'});
    return port;
  }}} : {};
  vm.runInNewContext(script, {
    document: {getElementById: id => nodes[id]}, navigator, TextDecoder, TextEncoder,
    setTimeout: fn => seen.timers.push(fn),
    window: {deviceHealth: {reset() { seen.taken = []; }, request: 'MESHABLE-CHECK 1\n',
      take(line) { const said = /meshable: Check: /.test(line); if (said) seen.taken.push(line); return said; }}}});
  return {nodes, seen, pull: () => pulled(new Error('gone')), note: () => nodes['cable-note'].textContent};
}
(async () => {
  let p = page({says: ['I (1) meshable: Movement\r\nI (2) meshable: Check: Mesh', 'able 0.1.265 on a X, running\r\nI (3) meshable: Check: gps works: 9\r\nI (4) mesh', 'able: Check: end, 1 work\r\n']});
  assert.ok(!p.nodes['cable-check'].disabled && !p.nodes['cable-drive'].disabled);
  await p.nodes['cable-check'].onclick();
  for (let i = 0; i < 9; i++) await wait();
  assert.deepEqual([p.seen.opened, p.seen.wrote, p.seen.taken.length], [[115200], 'MESHABLE-CHECK 1\n', 3]);
  assert.deepEqual({...p.seen.filters[0]}, {usbVendorId: 0x1209, usbProductId: 1});
  assert.match(p.note(), /how it is now/);
  p.seen.timers.forEach(fn => fn());
  assert.match(p.note(), /how it is now/);
  // Asked again, the port is closed first.
  await p.nodes['cable-check'].onclick();
  assert.deepEqual([p.seen.opened.length, p.seen.closed], [2, 1]);

  p = page({says: ['I (1) meshable: Bluetooth on\r\n']});
  await p.nodes['cable-check'].onclick();
  p.seen.timers.forEach(fn => fn());
  assert.match(p.note(), /does not answer.*0\.1\.265/);
  await wait();
  p.pull();
  for (let i = 0; i < 5; i++) await wait();
  assert.match(p.note(), /cable went out/);

  p = page({denied: true});
  await p.nodes['cable-check'].onclick();
  assert.match(p.note(), /No tracker chosen/);
  p = page();
  await p.nodes['cable-drive'].onclick();
  assert.deepEqual([p.seen.opened, p.seen.closed, p.seen.wrote], [[1200], 1, '']);
  assert.match(p.note(), /T1000-E should appear/);
  p = page({serial: false});
  assert.ok(p.nodes['cable-check'].disabled && /Chrome or Edge/.test(p.note()));
  console.log('Tracker on its cable: a report in pieces, silence, the cable out, nothing chosen, the update drive passed.');
})();
