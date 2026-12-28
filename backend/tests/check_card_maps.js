'use strict';
// The tool that writes maps onto memory cards (v0.1.258), with invented cards
// that can be full, pulled out or of any kind of name. The page around it is
// tried in a real browser by tools/check_map_page.py.
const assert = require('node:assert/strict');
const path = require('node:path');
require(path.join(__dirname, '../app/static/card-maps.js'));
const C = globalThis.MeshableCard;

const fault = name => Object.assign(new Error(name), { name });
class FileEntry {
  constructor(card, name, bytes) { Object.assign(this, { card, name, bytes, kind: 'file' }); }
  async getFile() { this.card.touch(); return new Blob([this.bytes]); }
  async createWritable() {
    this.card.touch();
    const aside = [], self = this;
    return {
      async write(b) {
        self.card.touch();
        self.card.room -= b.length;
        if (self.card.room < 0) throw fault('QuotaExceededError');
        aside.push(Buffer.from(b));
        if (self.card.pullAfter && --self.card.pullAfter === 0) self.card.out = true;
      },
      async close() { self.card.touch(); self.bytes = Buffer.concat(aside); },
      async abort() { aside.length = 0; }
    };
  }
}
class Folder {
  constructor(card, name) { Object.assign(this, { card, name, kind: 'directory', in: new Map() }); }
  async take(name, options, kind, make) {
    this.card.touch();
    const there = this.in.get(name);
    if (there && there.kind !== kind) throw fault('TypeMismatchError');
    if (!there && !(options && options.create)) throw fault('NotFoundError');
    if (!there) this.in.set(name, make());
    return this.in.get(name);
  }
  getDirectoryHandle(name, o) { return this.take(name, o, 'directory', () => new Folder(this.card, name)); }
  getFileHandle(name, o) { return this.take(name, o, 'file', () => new FileEntry(this.card, name, Buffer.alloc(0))); }
  async removeEntry(name) { this.card.touch(); if (!this.in.delete(name)) throw fault('NotFoundError'); }
  async *entries() { this.card.touch(); yield* [...this.in]; }
}
class Card {
  constructor(name = 'NO NAME') { this.room = 1e9; this.out = false; this.top = new Folder(this, name); }
  touch() { if (this.out) throw fault('NotFoundError'); }
  put(where, bytes) {
    let f = this.top;
    const parts = where.split('/'), last = parts.pop();
    for (const p of parts) { if (!f.in.has(p)) f.in.set(p, new Folder(this, p)); f = f.in.get(p); }
    f.in.set(last, new FileEntry(this, last, Buffer.from(bytes)));
  }
  get(where) { return where.split('/').reduce((f, p) => f && f.in.get(p), this.top); }
}
const map = n => Buffer.alloc(n, 7);

(async () => {
  // Names: what the device would make of them.
  assert.equal(C.plain('North America.pmtiles'), 'North America');
  assert.equal(C.plain('../../IDENT0.DAT'), '_.._IDENT0.DAT');
  assert.equal(C.plain('...'), 'Map');
  assert.equal(C.plain('x'.repeat(90)).length, 40);
  assert.equal(C.plain('a:b/c\\d"é.PMTILES'), 'a_b_c_d__');
  assert.deepEqual([C.megabytes(500), C.megabytes(2.5e6), C.megabytes(18303073)], ['1 kB', '2.4 MB', '17 MB']);

  // The folder is found or made, whatever was pointed at.
  let card = new Card();
  assert.equal(await C.mapsFolder(card.top, false), null);
  const made = await C.mapsFolder(card.top, true);
  assert.equal(made, card.get('MESHABLE/MAPS'));
  assert.equal(await C.mapsFolder(card.get('MESHABLE'), true), made);
  assert.equal(await C.mapsFolder(made, true), made);
  assert.equal(await C.mapsFolder(card.top, false), made);
  assert.deepEqual(await C.list(made), []);
  assert.deepEqual(await C.list(null), []);

  // Only maps are listed; the keys of an identity and hidden files are not.
  card.put('MESHABLE/IDENT0.DAT', 'secret');
  card.put('MESHABLE/MAPS/Old town.pmtiles', map(900));
  card.put('MESHABLE/MAPS/._Old town.pmtiles', map(4));
  card.put('MESHABLE/MAPS/COMING.PRT', map(9));
  card.put('MESHABLE/MAPS/harbour.PMTILES', map(30));
  assert.deepEqual((await C.list(made)).map(m => [m.name, m.size]), [['harbour', 30], ['Old town', 900]]);

  // From one to another, in pieces, with progress.
  const other = new Card('BACKUP');
  other.put('MESHABLE/IDENT0.DAT', 'another');
  const to = await C.mapsFolder(other.top, true), seen = [];
  for (const m of await C.list(made)) assert.equal((await C.put(to, m.name, m.size, m.file, (at, of) => seen.push([at, of]))).there, false);
  assert.ok(other.get('MESHABLE/MAPS/Old town.pmtiles').bytes.equals(map(900)));
  assert.deepEqual(seen.at(-1), [900, 900]);
  assert.equal(other.get('MESHABLE/IDENT0.DAT').bytes.toString(), 'another');
  assert.equal(card.get('MESHABLE/MAPS/Old town.pmtiles').bytes.length, 900);
  // Again: it is there. Another one of that name: beside it.
  assert.deepEqual(await C.put(to, 'OLD TOWN', 900, new Blob([map(900)])), { name: 'OLD TOWN', there: true });
  assert.equal((await C.put(to, 'Old town.pmtiles', 5, new Blob([map(5)]))).name, 'Old town 2');
  assert.equal((await C.put(to, 'Old town', 6, new Blob([map(6)]))).name, 'Old town 3');
  assert.equal(other.get('MESHABLE/MAPS/Old town.pmtiles').bytes.length, 900);

  // Trouble leaves nothing half behind, and says what it is.
  const files = () => [...to.in.keys()].sort().join('|'), before = files();
  other.room = 100;
  await assert.rejects(C.put(to, 'Big', 500, new Blob([map(500)])), e => C.words(e) === 'The card has no room for it.');
  other.room = 1e9;
  await assert.rejects(C.put(to, 'Short', 600, new Blob([map(500)])), e => /whole/.test(C.words(e)));
  assert.equal(files(), before);
  other.pullAfter = 1;
  await assert.rejects(C.put(to, 'Pulled', 500, new Blob([map(500)])), e => /not there any more/.test(C.words(e)));
  other.out = false;
  assert.equal(to.in.get('Pulled.pmtiles')?.bytes.length ?? 0, 0);
  assert.match(C.words(fault('SecurityError')), /Choose the card again/);
  assert.equal(C.words(fault('AbortError')), '');
  console.log('card maps: ok');
})().catch(e => { console.error(e); process.exit(1); });
