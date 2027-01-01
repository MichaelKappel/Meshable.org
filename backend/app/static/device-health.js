'use strict';
// How the connected device is doing (v0.1.254). The firmware writes what works
// and what does not into its boot log, one line per part
// (firmware/core/include/meshable/check/report.hpp):
//   Check: Meshable 0.1.254 on a T-LoRa Pager, running for 60 s
//   Check: sound works: heard; volume 60%
//   Check: end, 9 work, 0 to look at, 1 fail, 2 not tried
// This shows them in plain words. Nothing of it leaves this page.
(() => {
  const card = document.getElementById('health');
  const get = name => document.getElementById('health-' + name);
  const parts = new Map(Object.entries({
    radio: 'LoRa radio', bluetooth: 'Bluetooth', sound: 'Sound', vibration: 'Vibration', light: 'Keyboard light',
    keys: 'Keys', roller: 'Wheel or trackball', touch: 'Touch screen', tags: 'NFC tags', card: 'Memory card',
    storage: 'Saved contacts', battery: 'Battery', clock: 'Time', gps: 'GPS receiver', memory: 'Working memory', start: 'Last start',
    motion: 'Movement sensor', warmth: 'Warmth sensor', routes: 'Its routes',
  }));
  // Worst first; the class picks the mark in front.
  const results = new Map(Object.entries({
    fails: ['Does not work', 'stop'], look: ['Worth a look', 'warn'], untried: ['Not tried yet', 'open'], works: ['Works', ''], off: ['Off', 'open'],
  }));
  const order = [...results.keys()], names = [...parts.keys()];
  let found = new Map(), device = '';
  const word = (part, result) => part === 'card' && result === 'off' ? 'None in' : results.get(result)[0];
  const sorted = () => [...found].sort(([a, x], [b, y]) =>
    order.indexOf(x.result) - order.indexOf(y.result) || names.indexOf(a) - names.indexOf(b));
  function summary() {
    const n = result => [...found.values()].filter(f => f.result === result).length;
    const some = [[n('fails'), 'does not work', 'do not work'], [n('look'), 'is worth a look', 'are worth a look'], [n('untried'), 'was not tried yet', 'were not tried yet']]
      .filter(([k]) => k).map(([k, one, many]) => `${k} ${k === 1 ? one : many}`);
    return some.length ? `Of ${found.size} parts, ${some.join(', ')}.` : `All ${found.size} parts are fine.`;
  }
  function show() {
    const list = get('parts');
    list.replaceChildren(...sorted().flatMap(([part, {result, detail}]) => {
      const name = document.createElement('dt'), what = document.createElement('dd'), text = document.createElement('span');
      name.textContent = parts.get(part);
      text.textContent = word(part, result) + (detail ? ': ' + detail : '');
      what.className = results.get(result)[1];
      what.append(text);
      return [name, what];
    }));
    get('device').textContent = device;
    get('summary').textContent = summary();
    get('walk').hidden = ![...found.values()].some(f => f.result === 'untried');
    card.hidden = false;
    document.dispatchEvent(new Event('device-health'));
  }
  // One line of the log. True: it was part of a report.
  function take(text) {
    const said = text.match(/\bmeshable: Check: (.{1,200})/)?.[1];
    if (!said || !card) return false;
    const head = said.match(/^Meshable (\d+\.\d+\.\d+) on a ([\w -]{1,30}), /);
    if (head) {
      found = new Map();
      device = `Meshable ${head[1]} on a ${head[2]}`;
      note('');
      return true;
    }
    if (said.startsWith('end, ')) {
      if (found.size) show();
      return true;
    }
    const [, part, result, detail = ''] = said.match(/^(\w+) (\w+)(?:: (.+))?$/) || [];
    if (!parts.has(part) || !results.has(result)) return false;
    found.set(part, {result, detail});
    if (!card.hidden) show();  // a change after the whole report
    return true;
  }
  const report = () => !found.size ? '' : [device, ...sorted().map(([part, {result, detail}]) =>
    `${parts.get(part)}: ${word(part, result)}${detail ? ' (' + detail + ')' : ''}`)].join('\n');
  function note(text) { get('note').textContent = text; }
  // Another device may be connected next.
  function reset() {
    found = new Map();
    device = '';
    if (card) card.hidden = true;
  }
  if (card) get('copy').onclick = async () => {
    try { await navigator.clipboard.writeText(report()); note('Copied. It holds no names, messages or keys.'); }
    catch { note('Clipboard unavailable. Select the text to copy it.'); }
  };
  // The device answers this with its whole report, from v0.1.254 on.
  window.deviceHealth = {take, reset, report, request: 'MESHABLE-CHECK 1\n'};
})();
