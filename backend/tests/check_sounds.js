'use strict';
// The manual's sound buttons: the browser computes the device's own samples,
// plays them only on a press and at the chosen volume, and does nothing where
// sound is not available.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const script = fs.readFileSync(path.join(__dirname, '../app/static/sounds.js'), 'utf8');

function page({audio = true, box = true} = {}) {
  const log = [];
  const buttons = ['message', 'pairing', 'paired', 'channel', 'timer', 'astray', 'alarm'].map(name => ({
    dataset: {chime: name}, addEventListener(type, fn) { assert.equal(type, 'click'); this.click = fn; }}));
  const volume = {value: '60', addEventListener(type, fn) { assert.equal(type, 'input'); this.input = fn; }};
  const label = {textContent: ''}, classes = [];
  const nodes = {
    'sound-player': box ? {querySelectorAll: () => buttons, classList: {add: c => classes.push(c)}} : null,
    'sound-volume': volume, 'sound-volume-text': label};
  class AudioContext {
    constructor() { this.state = 'suspended'; this.destination = 'speaker'; log.push('context'); }
    resume() { this.state = 'running'; log.push('resume'); }
    createBuffer(channels, length, rate) {
      assert.deepEqual([channels, rate], [1, 16000]);
      const data = new Float32Array(length);
      return {data, getChannelData: () => data};
    }
    createBufferSource() {
      return {connect: to => assert.equal(to, 'speaker'), stop: () => log.push('stop'),
              start() { log.push(this.buffer.data); }};
    }
  }
  vm.runInNewContext(script, {document: {getElementById: id => nodes[id]}, window: audio ? {AudioContext} : {},
                              Math, Number, Int16Array, Float32Array});
  return {log, buttons, volume, label, classes};
}
const fingerprint = pcm => {
  let h = 2166136261;
  for (const x of pcm) {
    const v = Math.round(x * 32768) & 0xffff;
    for (const byte of [v & 255, v >> 8]) h = Math.imul(h ^ byte, 16777619) >>> 0;
  }
  return h.toString(16).padStart(8, '0');
};

// The same table is in firmware/tests/test_sound.cpp: samples and fingerprint.
const DEVICE = {
  20: {alarm: [15680, '4bd3934a'], pairing: [7680, '8ab228b6'], message: [5760, '98027b24'], timer: [14080, '0c51c40c'], paired: [6400, 'f51251ad'], channel: [2880, 'd36c932a'], astray: [9600, '2b8c9197']},
  60: {alarm: [15680, 'ea5d7a31'], pairing: [7680, '83db9c1a'], message: [5760, '8fb03c48'], timer: [14080, '37f5794c'], paired: [6400, '37c777c8'], channel: [2880, '48a466a0'], astray: [9600, '9c01ea72']},
  100: {alarm: [15680, 'eb094640'], pairing: [7680, '66771019'], message: [5760, '293582be'], timer: [14080, '14813060'], paired: [6400, 'd8974928'], channel: [2880, 'c48768f8'], astray: [9600, '37bb9275']},
};
for (const [volume, chimes] of Object.entries(DEVICE)) {
  const p = page();
  assert.deepEqual(p.classes, ['ready']);
  assert.equal(p.log.length, 0);  // no sound without a press
  p.volume.value = volume;
  p.volume.input();
  assert.equal(p.label.textContent, volume + '%');
  for (const button of p.buttons) {
    button.click();
    const pcm = p.log[p.log.length - 1];
    assert.deepEqual([pcm.length, fingerprint(pcm)], chimes[button.dataset.chime], button.dataset.chime);
  }
  // One context, woken once; a new chime ends the one before.
  assert.deepEqual(p.log.filter(x => typeof x === 'string'), ['context', 'resume', 'stop', 'stop', 'stop', 'stop', 'stop', 'stop']);
}
const off = page();
off.volume.value = '0';
off.volume.input();
off.buttons[0].click();
assert.equal(off.label.textContent, 'off');
assert.equal(off.log.length, 0);
assert.deepEqual(page({audio: false}).classes, []);
assert.equal(page({box: false}).buttons[0].click, undefined);
console.log('Sounds: device samples at three volumes, one at a time, off, and no audio support passed.');
