'use strict';
// What the installer finds out about the connected device before it asks
// anything (v0.1.249). Everything here only reads: chip fuses, the partition
// table, the first bytes of the installed program and checksums the chip
// computes itself. Saved data is never read into the browser.
(() => {
  // The two boards differ inside the chip: the T-Deck Plus uses an ESP32-S3
  // with 8 MB of memory built in, the Pager one without (its 8 MB sit beside
  // it). Each firmware can only start its own kind.
  const BOARDS = {pager:{name:'T-LoRa Pager', builtIn:0}, deck:{name:'T-Deck Plus', builtIn:1}};
  const PROGRAM = 'meshable_native_probe', HEADER = 288, SECTOR = 4096;
  const number = (b, i) => (b[i] | b[i+1] << 8 | b[i+2] << 16 | b[i+3] << 24) >>> 0;
  function text(bytes, at, size) {
    let out = '';
    for (let i = at; i < at + size && bytes[i]; i++) if (bytes[i] >= 32 && bytes[i] < 127) out += String.fromCharCode(bytes[i]);
    return out.trim();
  }
  const equal = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);

  // The rows of an ESP-IDF partition table, up to its checksum row or the first unused one.
  function partitions(bytes) {
    const rows = [];
    for (let i = 0; i + 32 <= bytes.length && bytes[i] === 0xaa && bytes[i+1] === 0x50; i += 32)
      rows.push({type:bytes[i+2], kind:bytes[i+3], offset:number(bytes,i+4), bytes:number(bytes,i+8), name:text(bytes,i+12,16)});
    return rows;
  }
  // The name a program built with ESP-IDF or Arduino gives itself, or null.
  function program(bytes) {
    if (!bytes || bytes.length < HEADER || bytes[0] !== 0xe9 || number(bytes,32) !== 0xabcd5432) return null;
    const version = text(bytes,48,32), name = text(bytes,80,32);
    const own = name === PROGRAM && version.match(/^(\d+\.\d+\.\d+)-(pager|deck)$/);  // from v0.1.249
    return {name, meshable:name === PROGRAM, version:own ? own[1] : '', board:own ? own[2] : ''};
  }
  function newer(a, b) {
    const x = a.split('.').map(Number), y = b.split('.').map(Number);
    const i = x.findIndex((v, n) => v !== y[n]);
    return i >= 0 && x[i] > y[i];
  }
  // The downloaded build against itself, before USB is touched: every image in
  // its own place, none over the saved data, made for this board and version.
  function plan(board, version, parts, files) {
    const rows = partitions(files[1].data);
    const saved = rows.find(r => r.type === 1 && r.kind === 2), home = rows.find(r => r.type === 0 && r.kind === 0);
    const app = program(files[2].data);
    if (!saved || !home) throw Error('The build has no place for saved data.');
    if (parts.some(p => p.offset < saved.offset + saved.bytes && Math.ceil((p.offset + p.bytes) / SECTOR) * SECTOR > saved.offset))
      throw Error('The build would overwrite saved data.');
    if (parts[2].offset !== home.offset || parts[2].bytes > home.bytes) throw Error('The build does not fit its place.');
    if (!app?.meshable || app.version !== version || app.board !== board)
      throw Error('The build is not Meshable '+version+' for the '+BOARDS[board].name+'.');
    return {saved};
  }

  // Looks at the device. `stop` is the reason why nothing may be written;
  // otherwise `erase` says whether saved data has to go.
  async function inspect(loader, {board, version, parts, files, keep}) {
    const facts = [], want = BOARDS[board];
    const note = (name, value, style = 'ok') => facts.push({name, value, style});
    const stop = reason => { facts[facts.length-1].style = 'stop'; return {facts, stop:reason, erase:false, warning:''}; };

    const security = await loader.getSecurityInfo();
    const bits = [1,2,4].filter(b => security.flashCryptCnt & b).length;
    const locks = [bits % 2 && 'flash encryption', security.parsedFlags.SECURE_BOOT_EN && 'secure boot',
      (security.parsedFlags.SECURE_DOWNLOAD_ENABLE || loader.secureDownloadMode) && 'restricted downloads'].filter(Boolean);
    note('Chip lock', locks.join(' and ') || 'None');
    if (locks.length) return stop('This chip is locked for other firmware. Writing to it could make it unusable for good.');

    const size = await loader.detectFlashSize();
    note('Flash memory', size?.replace('MB',' MB') || 'No answer');
    if (!(parseInt(size) >= 16 && /\dMB$/.test(size))) return stop('Meshable needs 16 MB of flash memory.');

    const builtIn = await loader.chip.getPsramCap(loader);
    const fits = builtIn === want.builtIn, other = Object.values(BOARDS).find(b => b !== want && b.builtIn === builtIn);
    note('Chip', fits ? 'Right for the '+want.name : other ? 'Looks like a '+other.name : 'Not the one in a '+want.name, fits ? 'ok' : 'warn');
    // Certain for the Pager firmware: it cannot start on a chip with built-in memory.
    if (!fits && board === 'pager')
      return stop('The Pager firmware cannot start on this chip. Choose your device at the top of the page.');

    // The chip's own checksum first; reading the table back only tells what
    // else is there. A wrong answer over USB must not look like another layout.
    const table = parts[1];
    const same = (await loader.flashMd5sum(table.offset, table.bytes)).toLowerCase() === table.md5;
    const there = same ? files[1].data : await loader.readFlash(table.offset, table.bytes);
    if (!same && (there.length !== table.bytes || equal(there, files[1].data)))
      throw Error('USB gives contradicting answers. Try another cable or port.');
    const rows = partitions(there), home = rows.find(r => r.type === 0 && r.kind === 0) || rows.find(r => r.type === 0);
    const now = home && program(await loader.readFlash(home.offset, HEADER));
    const back = !!now?.version && newer(now.version, version);
    note('Installed now',
      now?.meshable ? 'Meshable '+(now.version || 'before v0.1.249')+(now.version === version ? ', this version' : '')+(now.board && now.board !== board ? ' for the '+BOARDS[now.board].name : '') :
      now ? 'Another program'+(now.name && now.name !== 'arduino-lib-builder' ? ' ('+now.name+')' : '') :
      same ? 'No complete program, as after an interrupted installation' :
      rows.length ? 'Another program' : 'Nothing that can start',
      back || (now?.board && now.board !== board) ? 'warn' : 'ok');

    const mine = same && (!now || now.meshable), erase = !(keep && mine);
    note('Contacts and settings', !erase ? 'Stay on the device' : !keep ? 'Erased, as you chose' :
      mine ? '' : same ? 'Nothing to keep: they belong to another program' : 'Cannot stay: the memory is divided differently',
      erase ? 'warn' : 'ok');
    const warning = [
      !fits && 'This does not look like a '+want.name+'. Go on only if the device in your hand is one.',
      back && !erase && 'You are going back to an older version. It may not be able to read settings saved by the newer one.'
    ].filter(Boolean).join(' ');
    return {facts, stop:'', erase, warning};
  }
  window.deviceCheck = {plan, inspect, partitions, program, newer, name:board => BOARDS[board].name};
})();
