'use strict';
// What the installer finds out about the connected device before it asks
// anything (v0.1.249), and where an update goes (v0.1.257). Everything here
// only reads: chip fuses, the partition table, which program starts, its first
// bytes and checksums the chip computes itself. Saved data is never read into
// the browser.
(() => {
  // The two boards differ inside the chip: the T-Deck Plus uses an ESP32-S3
  // with 8 MB of memory built in, the Pager one without (its 8 MB sit beside
  // it). Each firmware can only start its own kind.
  const BOARDS = {pager:{name:'T-LoRa Pager', builtIn:0}, deck:{name:'T-Deck Plus', builtIn:1}};
  const PROGRAM = 'meshable_native_probe', HEADER = 288, SECTOR = 4096;
  // Layouts of earlier versions, row by row: type, kind, offset, bytes. Saved
  // data and the first program have the same place in all of them and in the
  // newest one, so a device gets a second place for the program and keeps both.
  const FORMER = [0x100000,0x300000].map(room => [[1,2,0x9000,0x6000],[1,1,0xf000,0x1000],[0,0,0x10000,room]]);
  const FIRST = 16, SECOND = 17;  // the kinds of the two program places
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
  // ESP-IDF's record of which program starts: two rows, each alone in its
  // sector. A row has a number, how far its program got and a checksum of the
  // number. Odd numbers are the first place, even ones the second; the highest
  // counts, unless its program was called off. No row at all: the first place.
  const FRESH = 0, GOOD = 2, UNKNOWN = 0xffffffff, ROW = 32;
  function checksum(bytes) {
    let sum = 0;
    for (const b of bytes) {
      sum ^= b;
      for (let i = 0; i < 8; i++) sum = sum >>> 1 ^ (sum & 1 ? 0xedb88320 : 0);
    }
    return ~sum >>> 0;
  }
  function row(bytes) {
    const count = number(bytes, 0), state = number(bytes, 24);
    if (!count || count === UNKNOWN || number(bytes, 28) !== checksum(bytes.subarray(0, 4))) return null;
    return {count, state, place:(count-1) % 2};
  }
  // Which of the two programs is known to run, and the row that has the device
  // try the other one. One that never said that it runs well does not count:
  // the update goes over it, never over the one the device can go back to.
  function choose(rows) {
    const known = rows.map(row), good = r => r && [GOOD, UNKNOWN].includes(r.state);
    const best = pick => known.reduce((at, r, i) => pick(r) && (at < 0 || r.count > known[at].count) ? i : at, -1);
    const proven = best(good), last = best(Boolean), runs = proven < 0 ? 0 : known[proven].place, next = 1 - runs;
    const sector = proven >= 0 ? 1 - proven : Math.max(last, 0);
    let count = Math.max(0, ...known.map(r => r?.count ?? 0)) + 1;
    if ((count-1) % 2 !== next) count++;
    const data = new Uint8Array(SECTOR).fill(0xff);
    [count, FRESH].forEach((v, i) => new DataView(data.buffer).setUint32(i*24, v, true));
    new DataView(data.buffer).setUint32(28, checksum(data.subarray(0, 4)), true);
    return {runs, next, sector, data};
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
    const saved = rows.find(r => r.type === 1 && r.kind === 2), app = program(files[2].data);
    const places = [FIRST, SECOND].map(kind => rows.find(r => r.type === 0 && r.kind === kind));
    const record = rows.find(r => r.type === 1 && r.kind === 0), home = places[0];
    if (!saved) throw Error('The build has no place for saved data.');
    if (!record || record.bytes !== 2*SECTOR || !places.every(Boolean) || home.bytes !== places[1].bytes)
      throw Error('The build has no two places for the program.');
    if (parts.some(p => p.offset < saved.offset + saved.bytes && Math.ceil((p.offset + p.bytes) / SECTOR) * SECTOR > saved.offset))
      throw Error('The build would overwrite saved data.');
    if (parts[2].offset !== home.offset || parts[2].bytes > home.bytes) throw Error('The build does not fit its place.');
    if (!app?.meshable || app.version !== version || app.board !== board)
      throw Error('The build is not Meshable '+version+' for the '+BOARDS[board].name+'.');
    return {saved, places, record};
  }

  // MD5 (RFC 1321): what the loader in the chip signs each of its reads with.
  function md5(bytes) {
    const turns = [[7,12,17,22],[5,9,14,20],[4,11,16,23],[6,10,15,21]], full = (bytes.length + 72) & ~63;
    const all = new Uint8Array(full), view = new DataView(all.buffer), sum = new Uint32Array([0x67452301,0xefcdab89,0x98badcfe,0x10325476]);
    all.set(bytes); all[bytes.length] = 0x80; view.setUint32(full-8, bytes.length*8, true);
    for (let at = 0; at < full; at += 64) {
      let [a,b,c,d] = sum;
      for (let i = 0; i < 64; i++) {
        const round = i >> 4, s = turns[round][i & 3];
        const f = round === 0 ? b & c | ~b & d : round === 1 ? d & b | ~d & c : round === 2 ? b ^ c ^ d : c ^ (b | ~d);
        const g = [i, 5*i+1, 3*i+5, 7*i][round] & 15;
        const x = (a + f + Math.floor(Math.abs(Math.sin(i+1)) * 2**32) + view.getUint32(at + g*4, true)) >>> 0;
        [a,b,c,d] = [d, (b + (x << s | x >>> 32-s)) >>> 0, b, c];
      }
      [a,b,c,d].forEach((v, i) => sum[i] += v);
    }
    return new Uint8Array(sum.buffer);
  }
  // Reads a piece of the flash. The loader ends each read with a checksum of
  // it. esptool-js 0.7.1 does not wait for that, and a question that follows at
  // once is lost in the chip: nothing answers any more. Seen on the owner's
  // Pager with v0.1.260, and repeated with the real loader (tools/check_loader.py).
  async function read(loader, at, bytes) {
    const data = await loader.readFlash(at, bytes), sum = await loader.transport.read(3000);
    if (data.length !== bytes || !equal(sum, md5(data))) throw Error('USB gives contradicting answers. Try another cable or port.');
    return data;
  }
  // Looks at the device. `stop` is the reason why nothing may be written;
  // otherwise `erase` says whether saved data has to go. If it stays, `steps`
  // are the writes in their order: {part, address, data}, `part` the number of
  // a downloaded file or null for the record of which program starts.
  async function inspect(loader, wish) {
    const about = {now:'the chip lock'};
    try { return await look(loader, wish, about); }
    catch (e) { e.during = about.now; throw e; }  // for the log: which question
  }
  async function look(loader, {board, version, parts, files, keep}, about) {
    const facts = [], want = BOARDS[board], {places, record} = plan(board, version, parts, files);
    const note = (name, value, style = 'ok') => facts.push({name, value, style});
    const stop = reason => { facts[facts.length-1].style = 'stop'; return {facts, stop:reason, erase:false, steps:[], old:'', warning:''}; };

    const security = await loader.getSecurityInfo();
    const bits = [1,2,4].filter(b => security.flashCryptCnt & b).length;
    const locks = [bits % 2 && 'flash encryption', security.parsedFlags.SECURE_BOOT_EN && 'secure boot',
      (security.parsedFlags.SECURE_DOWNLOAD_ENABLE || loader.secureDownloadMode) && 'restricted downloads'].filter(Boolean);
    note('Chip lock', locks.join(' and ') || 'None');
    if (locks.length) return stop('This chip is locked for other firmware. Writing to it could make it unusable for good.');

    about.now = 'the size of the memory';
    const size = await loader.detectFlashSize();
    note('Flash memory', size?.replace('MB',' MB') || 'No answer');
    if (!(parseInt(size) >= 16 && /\dMB$/.test(size))) return stop('Meshable needs 16 MB of flash memory.');

    about.now = 'the kind of chip';
    const builtIn = await loader.chip.getPsramCap(loader);
    const fits = builtIn === want.builtIn, other = Object.values(BOARDS).find(b => b !== want && b.builtIn === builtIn);
    note('Chip', fits ? 'Right for the '+want.name : other ? 'Looks like a '+other.name : 'Not the one in a '+want.name, fits ? 'ok' : 'warn');
    // Certain for the Pager firmware: it cannot start on a chip with built-in memory.
    if (!fits && board === 'pager')
      return stop('The Pager firmware cannot start on this chip. Choose your device at the top of the page.');

    // The chip's own checksum first; reading the table back only tells what
    // else is there. A wrong answer over USB must not look like another layout.
    about.now = 'how the memory is divided';
    const table = parts[1];
    const same = (await loader.flashMd5sum(table.offset, table.bytes)).toLowerCase() === table.md5;
    const there = same ? files[1].data : await read(loader, table.offset, table.bytes);
    if (!same && (there.length !== table.bytes || equal(there, files[1].data)))
      throw Error('USB gives contradicting answers. Try another cable or port.');
    const rows = partitions(there), ours = partitions(files[1].data);
    const like = (r, [type,kind,offset,bytes]) => r.type === type && r.kind === kind && r.offset === offset && r.bytes === bytes;
    const former = !same && FORMER.some(l => l.length === rows.length && l.every((want, i) => like(rows[i], want)));
    // Nothing there or only the beginning of the new layout, and our program
    // where it belongs: a cable was pulled in the moment the layout was
    // written. The saved data is still there.
    const cut = !same && rows.length <= ours.length && rows.every((r, i) => like(r, [ours[i].type,ours[i].kind,ours[i].offset,ours[i].bytes]));
    // Read twice: a wrong answer here would aim at the program that runs.
    let start = null;
    about.now = 'which program starts';
    if (same || former || cut) {
      const known = [];
      for (const sector of [0, 1]) {
        const at = record.offset + sector*SECTOR, one = await read(loader, at, ROW);
        if (one.length !== ROW || !equal(one, await read(loader, at, ROW)))
          throw Error('USB gives contradicting answers. Try another cable or port.');
        known.push(one);
      }
      start = choose(known);
    }
    const home = start ? places[start.runs] : rows.find(r => r.type === 0);
    about.now = 'the program that is installed';
    const now = home && program(await read(loader, home.offset, HEADER));
    const back = !!now?.version && newer(now.version, version);
    note('Installed now',
      now?.meshable ? 'Meshable '+(now.version || 'before v0.1.249')+(now.version === version ? ', this version' : '')+(now.board && now.board !== board ? ' for the '+BOARDS[now.board].name : '') :
      now ? 'Another program'+(now.name && now.name !== 'arduino-lib-builder' ? ' ('+now.name+')' : '') :
      same || former ? 'No complete program, as after an interrupted installation' :
      rows.length ? 'Another program' : 'Nothing that can start',
      back || (now?.board && now.board !== board) ? 'warn' : 'ok');

    const mine = (same || former) && (!now || now.meshable) || cut && !!now?.meshable, erase = !(keep && mine);
    note('Contacts and settings', !erase ? 'Stay on the device' : !keep ? 'Erased, as you chose' :
      mine ? '' : same || former ? 'Nothing to keep: they belong to another program' : 'Cannot stay: the memory is divided differently',
      erase ? 'warn' : 'ok');
    const old = erase || !now?.meshable ? '' : 'Meshable '+(now.version || 'from before v0.1.249');
    if (!erase && !same) note('Memory', 'Gets a second place for the program; nothing is erased');
    if (old) note('If the new version fails', 'The device goes back to '+old);
    // The program first, beside the one that runs. Then what lets it start:
    // the bootloader, if it is another one, the record, and last a new layout,
    // because the device still finds its way without one until that moment.
    const steps = [];
    if (!erase) {
      about.now = 'the bootloader';
      const boot = parts[0], known = (await loader.flashMd5sum(boot.offset, boot.bytes)).toLowerCase() === boot.md5;
      steps.push({part:2, address:places[start.next].offset, data:files[2].data});
      if (!known) steps.push({part:0, address:boot.offset, data:files[0].data});
      steps.push({part:null, address:record.offset + start.sector*SECTOR, data:start.data});
      if (!same) steps.push({part:1, address:table.offset, data:files[1].data});
    }
    const warning = [
      !fits && 'This does not look like a '+want.name+'. Go on only if the device in your hand is one.',
      back && !erase && 'You are going back to an older version. It may not be able to read settings saved by the newer one.'
    ].filter(Boolean).join(' ');
    return {facts, stop:'', erase, steps, old, warning};
  }
  window.deviceCheck = {plan, inspect, read, md5, choose, partitions, program, newer, name:board => BOARDS[board].name};
})();
