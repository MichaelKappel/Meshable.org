'use strict';
// The website's map maker without a page: reading vector tiles, colours, PNG and
// PMTiles, how much a square is, and the names on a tile. The page around it is
// tried in a real browser by tools/check_map_page.py.
const assert = require('node:assert/strict');
const zlib = require('node:zlib');
const path = require('node:path');
require(path.join(__dirname, '../app/static/map-tiles.js'));
const { town, LAT, LON, U } = require('./map_town.js');
const M = globalThis.MeshableMap;

// Places and tile numbers, with the numbers of the PMTiles specification.
assert.deepEqual([[0, 0, 0], [1, 0, 0], [1, 0, 1], [1, 1, 1], [1, 1, 0], [2, 0, 0], [12, 3423, 1763]].map(t => M.tileNumber(...t)),
  [0, 1, 2, 3, 4, 5, 19078479]);
const seen = new Set();
for (let x = 0; x < 16; ++x) for (let y = 0; y < 16; ++y) seen.add(M.tileNumber(4, x, y));
assert.equal(seen.size, 256);
assert.equal(Math.min(...seen), 85);
for (const [lat, lon] of [[41.8781, -87.6298], [-33.8688, 151.2093], [0, 0], [84, 179]]) {
  assert.ok(Math.abs(M.yToLat(M.latToY(lat)) - lat) < 1e-9);
  assert.ok(Math.abs(M.xToLon(M.lonToX(lon)) - lon) < 1e-9);
}
assert.equal(Math.floor(M.lonToX(-87.6298) * 2 ** 14), 4203);
assert.equal(Math.floor(M.latToY(41.8781) * 2 ** 14), 6089);
assert.equal(M.latToY(90), M.latToY(85.0511));

// A vector tile comes back as it was made.
const n = 2 ** 13, at = [13, Math.floor((M.lonToX(LON) + 0.02 * U) * n), Math.floor((M.latToY(LAT) - 0.28 * U) * n)];
const layers = M.readTile(town(...at));
assert.equal(layers.place.features[0].tags.name, 'Ferrybank');
assert.equal(layers.place.features[0].tags.rank, 6);
assert.equal(layers.building.extent, 4096);
assert.ok(layers.building.features.length > 50);
const house = layers.building.features[0];
assert.equal(house.kind, 3);
assert.deepEqual(house.parts(), house.parts(), 'read twice');
assert.equal(house.parts()[0].length, 8);
assert.deepEqual(M.readTile(new Uint8Array(0)), {});
// A damaged one is an error, never an endless loop.
const whole = town(...at);
let refused = 0;
for (let i = 1; i < 400; ++i) {
  const x = Uint8Array.from(whole.subarray(0, whole.length - (i % 2) * i));
  x[(i * 7919) % x.length] ^= 1 + i % 255;
  try { for (const l of Object.values(M.readTile(x))) l.features.forEach(f => f.parts()); } catch (e) { ++refused; assert.ok(e instanceof Error); }
}
assert.ok(refused > 100);

// Colours: the style's own stay exact, everything else finds a near one.
for (const style of ['light', 'dark']) {
  const colours = M.palette(style), nearest = M.indexer(colours);
  assert.ok(colours.length <= 256 && colours.length > 60);
  for (const hex of Object.values(M.STYLES[style])) {
    const c = [1, 3, 5].map(i => parseInt(hex.slice(i, i + 2), 16));
    assert.deepEqual(colours[nearest(...c)], c, `${style} ${hex}`);
  }
  for (let i = 0; i < 500; ++i) {
    const c = [i * 37 % 256, i * 91 % 256, i * 53 % 256], got = colours[nearest(...c)];
    const far = (a, b) => 3 * (a[0] - b[0]) ** 2 + 6 * (a[1] - b[1]) ** 2 + (a[2] - b[2]) ** 2;
    const best = Math.min(...colours.map(o => far(o, c)));
    assert.ok(far(got, c) <= best * 2 + 900);
  }
}

// How much a square is: what the service allows, and no tile twice.
const p = M.plan(41.8781, -87.6298, 25, 7, 16);
assert.ok(Math.abs((p.bounds[3] - p.bounds[1]) * 111.32 - 25) < 0.01);
assert.equal(new Set(p.jobs.map(j => `${j.z}/${j.x}/${j.y}`)).size, p.jobs.length);
assert.deepEqual([...new Set(p.jobs.map(j => j.z))], [6, 7, 8, 9, 10, 11, 12, 13, 14]);
assert.ok(p.finer && p.jobs.length < 500);
assert.ok(M.plan(41.8781, -87.6298, 80, 7, 15).jobs.length < 3000);
assert.ok(!M.plan(41.8781, -87.6298, 80, 7, 15).finer);
assert.ok(M.plan(78, 15, 80, 7, 15).jobs.length > 3000);
for (const [lat, lon] of [[-16.5, 179.99], [84.9, 0], [0, -180]]) for (const j of M.plan(lat, lon, 50, 7, 15).jobs)
  assert.ok(j.x >= 0 && j.y >= 0 && j.x < 2 ** j.z && j.y < 2 ** j.z);

// Drawing, on a canvas that writes down what it is told. Text is 6 pixels a letter.
function canvas() {
  const log = [];
  const ctx = new Proxy({ measureText: t => ({ width: 6 * t.length }) }, {
    get: (o, k) => k in o ? o[k] : (...a) => { log.push([k, o, ...a]); },
    set: (o, k, v) => { o[k] = v; return true; },
  });
  return { ctx, log, words: () => log.filter(l => l[0] === 'fillText').map(l => l.slice(2)) };
}
const c = canvas();
M.drawTile(c.ctx, layers, 13, 'light');
assert.equal(c.log[0][0], 'fillRect');
const words = c.words();
assert.ok(words.some(w => w[0] === 'Ferrybank'));
for (const [text, x, y] of words) assert.ok(x - 3 * text.length >= 0 && x + 3 * text.length <= 512 && y > 5 && y < 507, `${text} is cut off`);
const deep = canvas(), m = 2 ** 14;
let streets = [];
for (let dx = -1; dx <= 0; ++dx) for (let dy = -1; dy <= 0; ++dy) {
  const d = canvas();
  M.drawTile(d.ctx, M.readTile(town(14, Math.round(M.lonToX(LON) * m) + dx, Math.round(M.latToY(LAT) * m) + dy)), 14, 'dark');
  streets.push(...d.words().map(w => w[0]));
}
assert.ok(streets.includes('Main Street') && !words.some(w => w[0] === 'Main Street'));
M.drawTile(deep.ctx, {}, 14, 'dark', 2, 1, 1);  // nothing there: only the ground
assert.equal(deep.log.filter(l => l[0] === 'fill').length, 0);

// One tile as PNG, and many as one file, read back with Node's own zlib.
const varints = bytes => { const out = []; let v = 0, s = 1; for (const b of bytes) { v += (b & 127) * s; s *= 128; if (b < 128) { out.push(v); v = 0; s = 1; } } return out; };
(async () => {
  const colours = M.palette('light'), pixels = Uint8Array.from({ length: 65536 }, (_, i) => (i >> 4) % colours.length);
  const file = Buffer.from(await M.png(pixels, colours));
  assert.equal(file.subarray(1, 4).toString(), 'PNG');
  const parts = {};
  for (let i = 8; i < file.length;) {
    const size = file.readUInt32BE(i), name = file.toString('latin1', i + 4, i + 8);
    parts[name] = file.subarray(i + 8, i + 8 + size);
    assert.equal(file.readUInt32BE(i + 8 + size), zlib.crc32(file.subarray(i + 4, i + 8 + size)));
    i += 12 + size;
  }
  assert.deepEqual(Object.keys(parts), ['IHDR', 'PLTE', 'IDAT', 'IEND']);
  const lines = zlib.inflateSync(parts.IDAT);
  assert.equal(lines.length, 256 * 257);
  for (let y = 0; y < 256; ++y) assert.ok(lines[y * 257] === 0 && lines.subarray(y * 257 + 1, y * 257 + 257).equals(Buffer.from(pixels.subarray(y * 256, y * 256 + 256))));

  const a = new M.Archive([-1, -2, 3, 4], { name: 'x' });
  for (let x = 0; x < 64; ++x) for (let y = 0; y < 64; ++y) a.add(6, x, y, Uint8Array.of(x < 32 ? 7 : x * 64 + y & 255, x < 32 ? 0 : x));
  a.add(5, 3, 4, Uint8Array.of(1, 2, 3));
  for (const perLeaf of [100, 1e6]) {
    const raw = Buffer.concat(await a.finish(perLeaf));
    const h = [...Array(11)].map((_, i) => Number(raw.readBigUInt64LE(8 + 8 * i)));
    assert.equal(raw.toString('latin1', 0, 7) + raw[7], 'PMTiles3');
    assert.deepEqual([...raw.subarray(96, 102)], [0, 2, 1, 2, 5, 6]);
    assert.deepEqual([0, 1, 2, 3].map(i => raw.readInt32LE(102 + 4 * i)), [-1e7, -2e7, 3e7, 4e7]);
    assert.equal(h[6] + h[7], raw.length);
    assert.equal(h[8], 4097);
    assert.ok(h[1] <= 16384 - 127);
    assert.equal(JSON.parse(zlib.gunzipSync(raw.subarray(h[2], h[2] + h[3]))).name, 'x');
    const read = (from, size) => {
      const v = varints(zlib.gunzipSync(raw.subarray(from, from + size))), k = v.shift();
      let id = 0, end = 0;
      return Array.from({ length: k }, (_, i) => {
        id += v[i];
        const place = v[3 * k + i] ? v[3 * k + i] - 1 : end;
        end = place + v[2 * k + i];
        return { id, run: v[k + i], size: v[2 * k + i], place };
      });
    };
    let entries = read(127, h[1]);
    assert.equal(entries.some(e => !e.run), perLeaf === 100);
    entries = entries.flatMap(e => e.run ? [e] : read(h[4] + e.place, e.size));
    const tile = id => { const e = entries.find(q => id >= q.id && id < q.id + q.run); return raw.subarray(h[6] + e.place, h[6] + e.place + e.size); };
    assert.equal(entries.reduce((s, e) => s + e.run, 0), 4097);
    assert.deepEqual([...tile(M.tileNumber(5, 3, 4))], [1, 2, 3]);
    for (const [x, y] of [[0, 0], [31, 63], [32, 0], [63, 63], [40, 17]])
      assert.deepEqual([...tile(M.tileNumber(6, x, y))], x < 32 ? [7, 0] : [x * 64 + y & 255, x]);
  }
  console.log('map tiles: read, drawn, coloured and packed as the formats say');
})().catch(e => { console.error(e); process.exit(1); });
