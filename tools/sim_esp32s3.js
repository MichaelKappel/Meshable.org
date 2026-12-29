// A simulated ESP32-S3 behind navigator.serial, for tools/check_browser.py
// (v0.1.244). It speaks the ROM and stub loader protocol of Espressif's
// serial flasher (SLIP frames, registers, RAM upload, compressed writes, MD5,
// flash reads) so the real installer page and the real esptool-js run
// unchanged, and it keeps a 16 MB flash that the test compares byte for byte.
// Its USB port follows the ESP32-S3 manual: DTR alone arms download mode, RTS
// alone resets the core without reading the BOOT button again, both released
// disarms. Starting the firmware makes the port vanish and return as a new
// one, as on the device. Not a model of flash timing or of the CPU.
(() => {
  const SIZE = 16 * 1024 * 1024;
  const le = (b, i) => (b[i] | b[i + 1] << 8 | b[i + 2] << 16 | b[i + 3] << 24) >>> 0;
  const bytes32 = v => [v & 255, v >>> 8 & 255, v >>> 16 & 255, v >>> 24 & 255];
  const chip = window.simChip = {
    flash: new Uint8Array(SIZE).fill(0xff),
    chipId: 9,            // ESP32-S3
    bootButton: false,    // held: the next chip reset reads it
    pullAfter: null,      // USB pulled after this many compressed blocks
    flipAt: null,         // this flash byte does not take the write
    spoilAt: null,        // this byte changes by itself with the next write
    lies: false,          // a checksum arrives wrong, as over a bad cable
    psram: 0,             // memory built into the chip: 0 none (Pager), 1 8 MB (T-Deck Plus)
    flashId: 0x1840ef,    // 16 MB
    flags: 0, cryptCount: 0,  // the security fuses
    openFails: false,     // another program holds the port
    heard: '',            // what the running program was sent
    stuck: false,         // it does not take what it is sent
    health: [],           // its answer to the wish for a report, given once
    bootLog: ['ESP-ROM:esp32s3-20210327', 'Meshable display ready: Pager'],
    mode: 'app', running: 0, erases: 0, writes: [], resets: []
  };
  let strapDownload = false, forced = false, stub = false, deflate = null;
  let regs = new Map(), port = null, ports = [], signals = {dtr: false, rts: false};
  const listeners = new Set();

  function enter(mode, how) {
    chip.resets.push(how + ':' + mode);
    chip.mode = mode;
    stub = false;
    deflate = null;
    regs = new Map();
    if (mode === 'app') {
      chip.running++;
      vanish();
      setTimeout(() => {
        port = new Port();
        ports = [port];
        port.greeting = chip.bootLog.map(l => l + '\r\n').join('');
      }, 300);
    }
  }
  function chipReset(how) {      // reads the BOOT button
    strapDownload = chip.bootButton;
    forced = false;
    enter(strapDownload ? 'download' : 'app', how);
  }
  function coreReset() {         // does not
    enter(forced || strapDownload ? 'download' : 'app', 'usb');
  }
  function vanish() {
    const old = port;
    port = null;
    ports = [];
    if (!old) return;
    old.lost();
    for (const fn of listeners) fn({target: old, type: 'disconnect'});
  }
  chip.powerOn = held => { chip.bootButton = held; strapDownload = held; forced = false;
    chip.mode = held ? 'download' : 'app'; stub = false; port = new Port(); ports = [port]; };
  chip.unplug = vanish;
  chip.restart = log => { chip.bootLog = log; enter('app', 'self'); };  // by itself
  chip.replug = held => chip.powerOn(!!held);
  chip.say = lines => port.send(new TextEncoder().encode(lines.map(l => l + '\r\n').join('')));  // while it runs

  const slip = body => {
    const out = [0xc0];
    for (const b of body) b === 0xc0 ? out.push(0xdb, 0xdc) : b === 0xdb ? out.push(0xdb, 0xdd) : out.push(b);
    out.push(0xc0);
    return Uint8Array.from(out);
  };
  const GPIO_STRAP = 0x60004038, OPTION1 = 0x6000812c, WDT0 = 0x60008098, WDTKEY = 0x600080b0;
  function readReg(a) {
    if (a === GPIO_STRAP) return strapDownload ? 0 : 8;
    if (a === OPTION1) return forced ? 1 : 0;
    if (a === 0x60002058) return chip.flashId;
    if (a === 0x60007054) return chip.psram << 3;
    if (a === 0x60002000) return 0;           // SPI command finished
    if (a === 0x40001000) return 9;           // chip magic
    return regs.get(a) ?? 0;
  }
  function writeReg(a, v, mask) {
    const next = ((readReg(a) & ~mask) | (v & mask)) >>> 0;
    regs.set(a, next);
    if (a === OPTION1) forced = !!(next & 1);
    if (a === WDT0 && next >>> 31 && regs.get(WDTKEY) === 0x50d83aa1)
      setTimeout(() => chipReset('watchdog'), 20);
  }

  class Port {
    constructor() { this.greeting = ''; this.opened = false; this.gone = false; this.partial = []; this.escape = false; this.inside = false; }
    getInfo() { return {usbVendorId: 0x303a, usbProductId: 0x1001}; }
    async open() {
      if (chip.openFails) throw new DOMException('Failed to open serial port.', 'NetworkError');
      if (this.gone) throw new DOMException('The device has been lost.', 'NetworkError');
      if (this.opened) throw new DOMException('The port is already open.', 'InvalidStateError');
      this.opened = true;
      this.readable = new ReadableStream({start: c => { this.out = c; },
        cancel: () => { this.out = null; this.readable = null; }});
      this.writable = new WritableStream({write: d => this.take(d)});
      if (this.greeting) { this.send(new TextEncoder().encode(this.greeting)); this.greeting = ''; }
    }
    async close() {
      if (this.readable?.locked || this.writable?.locked) throw new TypeError('Cannot cancel a locked stream');
      this.opened = false; this.readable = this.writable = null; this.out = null;
    }
    lost() {
      this.gone = true;
      const e = new DOMException('The device has been lost.', 'NetworkError');
      try { this.out?.error(e); } catch { /* already closed */ }
      this.out = null;
      this.readable = null;  // as the Web Serial standard does; writable goes with its next write
    }
    send(d) { try { this.out?.enqueue(d); } catch { /* cancelled */ } }
    async setSignals(s) {
      if (this.gone || !this.opened) throw new DOMException('The device has been lost.', 'NetworkError');
      const before = signals;
      signals = {dtr: s.dataTerminalReady ?? before.dtr, rts: s.requestToSend ?? before.rts};
      if (signals.dtr && !signals.rts) forced = true;
      else if (!signals.dtr && !signals.rts) { if (chip.mode === 'app') forced = false; }
      else if (!signals.dtr && signals.rts && !(before.rts && !before.dtr)) coreReset();
    }
    async take(data) {
      if (this.gone) this.writable = null;
      if (this.gone) throw new DOMException('The device has been lost.', 'NetworkError');
      if (chip.mode !== 'download') {
        if (chip.stuck) await new Promise(() => {});
        chip.heard += new TextDecoder().decode(data);
        // The running program answers as firmware/core/include/meshable/clock/keeper.hpp does,
        // and from v0.1.254 on with the report of check/report.hpp.
        if (/^MESHABLE-CHECK 1$/m.test(chip.heard)) chip.say(chip.health.splice(0));
        if (/^MESHABLE-TIME 1 \d+ -?\d+ [0-4] (12|24)$/m.test(chip.heard))
          this.send(new TextEncoder().encode('I (900) meshable: Clock: Sat 26 Dec 2026, 19:35:52, from your computer\r\n'));
        return;
      }
      for (const b of data) {
        if (b === 0xc0) {
          if (this.inside && this.partial.length) { const f = this.partial; this.partial = []; this.inside = false; await this.frame(f); }
          else { this.inside = true; this.partial = []; }
        } else if (this.inside) {
          if (this.escape) { this.partial.push(b === 0xdc ? 0xc0 : 0xdb); this.escape = false; }
          else if (b === 0xdb) this.escape = true;
          else this.partial.push(b);
        }
      }
    }
    reply(op, value = 0, body = []) {
      const data = [...body, 0, 0];
      this.send(slip([1, op, data.length & 255, data.length >> 8, ...bytes32(value), ...data]));
    }
    async frame(f) {
      if (this.deaf) return;
      if (this.reading) return this.acknowledged();
      const op = f[1], d = Uint8Array.from(f.slice(8));
      switch (op) {
        case 0x08: for (let i = 0; i < 8; i++) this.reply(op, stub ? 0 : 0x20120707); return;
        case 0x14: return this.reply(op, 0, [...bytes32(chip.flags), chip.cryptCount, 0, 0, 0, 0, 0, 0, 0, ...bytes32(chip.chipId), ...bytes32(0)]);
        case 0x0a: return this.reply(op, readReg(le(d, 0)));
        case 0x09: writeReg(le(d, 0), le(d, 4), le(d, 8)); return this.reply(op);
        case 0x06: this.reply(op); if (le(d, 0) === 0) { stub = true; this.send(slip([0x4f, 0x48, 0x41, 0x49])); } return;
        case 0xd0: chip.erases++; chip.flash.fill(0xff); return this.reply(op);
        case 0x10: deflate = {size: le(d, 0), offset: le(d, 12), blocks: 0, data: []}; return this.reply(op);
        case 0x11: return this.block(op, d);
        case 0x12: await this.finish(); return this.reply(op);
        case 0x13: {
          const at = le(d, 0), n = le(d, 4);
          const hex = await window.simMd5(Array.from(chip.flash.subarray(at, at + n)));
          return this.reply(op, 0, hex.match(/../g).map(x => parseInt(x, 16) ^ (chip.lies ? 1 : 0)));
        }
        case 0xd2: this.reading = {from: le(d, 0), at: le(d, 0), end: le(d, 0) + le(d, 4), block: le(d, 8)}; this.reply(op); return this.more();
        default: return this.reply(op);  // RAM upload, SPI set-up, baud rate
      }
    }
    more() {
      const r = this.reading;
      const n = Math.min(r.block, r.end - r.at);
      this.send(slip(chip.flash.subarray(r.at, r.at + n)));
      r.at += n;
    }
    acknowledged() {
      const r = this.reading;
      if (r.at < r.end) return this.more();
      this.reading = null;
      // The real loader ends a read with its checksum, and does not hear what
      // is sent before that (v0.1.261; tools/check_loader.py runs the real one).
      this.deaf = true;
      const {from, end} = r;
      setTimeout(async () => {
        const hex = await window.simMd5(Array.from(chip.flash.subarray(from, end)));
        this.deaf = false;
        this.send(slip(hex.match(/../g).map(x => parseInt(x, 16))));
      }, 3);
    }
    async block(op, d) {
      if (!deflate) return;
      if (chip.pullAfter !== null && chip.pullAfter-- === 0) { chip.pullAfter = null; await this.finish(true); return vanish(); }
      const n = le(d, 0);
      let sum = 0xef;
      for (const b of d.subarray(16)) sum ^= b;
      if (d.length !== 16 + n || le(d, 4) !== deflate.blocks) throw Error('bad block');
      deflate.blocks++;
      deflate.data.push(d.slice(16));
      this.reply(op);
    }
    // Decompress and program. A partial stream leaves a partial image.
    async finish(partial = false) {
      if (!deflate) return;
      const {offset, size, data} = deflate;
      deflate = null;
      const image = new Uint8Array(size);
      let n = 0;
      try {
        const reader = new Blob(data).stream().pipeThrough(new DecompressionStream('deflate')).getReader();
        for (;;) { const {value, done} = await reader.read(); if (done) break; image.set(value, n); n += value.length; }
      } catch (e) { if (!partial) throw e; }
      if (!partial && n !== size) throw Error('image is ' + n + ' of ' + size + ' bytes');
      const end = Math.ceil((offset + size) / 4096) * 4096;
      chip.flash.fill(0xff, offset, end);
      chip.flash.set(image.subarray(0, n), offset);
      if (chip.flipAt !== null && chip.flipAt >= offset && chip.flipAt < offset + n) { chip.flash[chip.flipAt] ^= 1; chip.flipAt = null; }
      if (chip.spoilAt !== null) { chip.flash[chip.spoilAt] ^= 1; chip.spoilAt = null; }
      chip.writes.push([offset, n]);
    }
  }
  const serial = {
    async requestPort() {
      if (chip.noPort) throw new DOMException('No port selected by the user.', 'NotFoundError');
      return port;
    },
    async getPorts() { return ports.slice(); },
    addEventListener(name, fn) { if (name === 'disconnect') listeners.add(fn); },
    removeEventListener(name, fn) { listeners.delete(fn); }
  };
  Object.defineProperty(Navigator.prototype, 'serial', {configurable: true, get: () => serial});
  chip.powerOn(false);
})();
