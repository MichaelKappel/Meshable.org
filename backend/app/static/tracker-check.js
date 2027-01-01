'use strict';
// A T1000-E with Meshable on its cable (v0.1.265): how it is, and its update drive.
// The browser talks to it directly; nothing of what it says leaves the page.
// device-health.js shows the report, which has the same lines as a Pager's.
(() => {
  const get = id => document.getElementById(id);
  const usb = {usbVendorId: 0x1209, usbProductId: 0x0001};  // what our program calls itself
  let port = null, reader = null, answered = false;
  const say = text => { get('cable-note').textContent = text; };
  async function close() {
    try { await reader?.cancel(); } catch { /* it is gone */ }
    try { await port?.close(); } catch { /* it is gone */ }
    port = reader = null;
  }
  async function open(baudRate) {
    await close();
    port = await navigator.serial.requestPort({filters: [usb]});
    await port.open({baudRate});
  }
  // Lines as they come, until the port is closed or the cable is out.
  async function listen() {
    const text = new TextDecoder();
    let rest = '';
    reader = port.readable.getReader();
    for (;;) {
      const {value, done} = await reader.read();
      if (done) return;
      const lines = (rest + text.decode(value, {stream: true})).split(/\r?\n/);
      rest = lines.pop().slice(-300);
      for (const line of lines) {
        if (!window.deviceHealth.take(line)) continue;
        if (/Check: end, /.test(line)) { answered = true; say('This is how it is now. Ask again whenever you like.'); }
      }
    }
  }
  const trouble = error => say(error.name === 'NotFoundError'
    ? 'No tracker chosen. It is in the list only with Meshable on it, and its cable in.'
    : 'The tracker could not be opened. Close other programs that use it, take the cable out and in, and try again.');
  async function check() {
    say('Choose “Meshable tracker” in the list of your browser.');
    window.deviceHealth.reset();
    answered = false;
    try {
      await open(115200);
      say('Asking it…');
      listen().catch(() => {}).finally(() => { if (!answered) say('The cable went out before it answered.'); });
      const out = port.writable.getWriter();
      await out.write(new TextEncoder().encode(window.deviceHealth.request));
      out.releaseLock();
      setTimeout(() => { if (!answered) say('It does not answer. This needs v0.1.265 or later on the tracker.'); }, 6000);
    } catch (error) { trouble(error); }
  }
  // Opened at this speed, it starts its update drive; Arduino boards do the same.
  async function drive() {
    say('Choose “Meshable tracker” in the list of your browser.');
    try {
      await open(1200);
      await close();
      say('A drive named T1000-E should appear within some seconds. Copy the new file onto it.');
    } catch (error) { trouble(error); }
  }
  if (!('serial' in navigator)) {
    say('This browser cannot talk to USB devices. Use Chrome or Edge on a computer.');
    return;
  }
  get('cable-check').disabled = get('cable-drive').disabled = false;
  get('cable-check').onclick = check;
  get('cable-drive').onclick = drive;
  navigator.serial.addEventListener('disconnect', event => { if (event.target === port) { port = reader = null; } });
})();
