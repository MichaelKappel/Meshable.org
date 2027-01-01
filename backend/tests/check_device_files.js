'use strict';
// The page that opens files of devices (v0.1.264): routes as devices, trackers and
// other programs write them, a map read back, and conversations with the names
// from the identity beside them. The page itself is tried by tools/check_map_page.py.
const assert = require('node:assert/strict');
const path = require('node:path');
require(path.join(__dirname, '../app/static/map-tiles.js'));
require(path.join(__dirname, '../app/static/device-files.js'));
const F = globalThis.MeshableFiles, M = globalThis.MeshableMap;

const bytes = (...parts) => Buffer.concat(parts.map(p => typeof p === 'string' ? Buffer.from(p) : Array.isArray(p) ? Buffer.from(p) : p));
const u32 = n => { const b = Buffer.alloc(4); b.writeUInt32LE(n >>> 0); return b; };
function file(magic, version, round, body) {
  const f = bytes(magic, [version, 0, 0, 0], u32(round), u32(body.length), body);
  return new Uint8Array(bytes(f, u32(F.sum(f))));
}
const id = n => Buffer.alloc(16, n);
const card = (n, name) => bytes('MC', [1, 0], id(n), [1, 0, 1, 7], [name.length], name);
const message = (flags, state, who, text, when) => bytes([flags, state, 0], Buffer.alloc(8, 9), u32(0), when === undefined ? [] : u32(when), who, [Buffer.byteLength(text)], text);

(async () => {
  // A tracker's route, a device's own, and one of another program.
  const tracker = '<?xml version="1.0" encoding="UTF-8"?>\n<gpx version="1.1" creator="Meshable" xmlns="http://www.topografix.com/GPX/1/1">\n<trk><name>2026-12-31 0911 UTC</name><cmt>stopped  </cmt><src>copy</src><number>1</number><trkseg>\n'
    + '                 <trkpt lat="+043.0700000" lon="-089.4000000"><time>2026-12-31T09:11:41Z</time></trkpt>\n'
    + '                 <trkpt lat="+043.0800000" lon="-089.4000000"><time>2026-12-31T09:21:41Z</time></trkpt>\n'
    + '</trkseg><trkseg><trkpt lat="+043.0900000" lon="-089.4000000"><time>2026-12-31T09:41:41Z</time></trkpt>\n</trkseg></trk></gpx>\n';
  let r = F.route(tracker, '12310911.GPX');
  assert.equal(r.name, '2026-12-31 0911 UTC');
  assert.deepEqual(r.parts.map(p => p.length), [2, 1]);
  assert.deepEqual(r.parts[0][0], { lat: 43.07, lon: -89.4, when: Date.UTC(2026, 11, 31, 9, 11, 41) / 1000 });
  assert.ok(Math.abs(r.length - 1112) < 2 && r.to - r.from === 1800 && r.places === 3);
  r = F.route('<gpx><rte><rtept lon=\'7.5\' lat=\'47.5\'/><rtept lat="47.6" lon="7.5"></rtept></rte><wpt lat="1" lon="1"/></gpx>', 'Alps.gpx');
  assert.ok(r.name === 'Alps' && r.places === 2 && !r.from);
  assert.equal(F.route('<gpx><trk><name>A &amp; B &lt;i&gt;</name><trkseg><trkpt lat="1" lon="2"/></trkseg></trk></gpx>').name, 'A & B <i>');
  for (const bad of ['', 'no', '<gpx></gpx>', '<trkpt lat="91" lon="0"/>', '<trkpt lat="x" lon="y"/>', '<trkpt']) assert.equal(F.route(bad), null);
  assert.equal(F.far(16093.44), '10 miles (16 km)');
  assert.equal(F.long(5400), '1 h 30 min');

  // A map as the map page makes it, with leaves of its directory.
  const archive = new M.Archive([-90, 40, -80, 50]);
  for (let z = 3; z < 8; ++z) for (let x = 0; x < 2 ** z; x += 3) for (let y = 0; y < 2 ** z; y += 5) archive.add(z, x, y, Buffer.from(`${z}/${x}/${y}`));
  for (const perLeaf of [100000, 50]) {
    const map = await F.MapFile.open(new Blob(await archive.finish(perLeaf)), 'Town');
    assert.ok(map.least === 3 && map.most === 7 && map.bounds[0] === -90 && map.kind === 2);
    for (const [z, x, y] of [[3, 0, 0], [5, 9, 20], [7, 126, 125]]) assert.equal(Buffer.from(await map.tile(z, x, y)).toString(), `${z}/${x}/${y}`);
    for (const [z, x, y] of [[3, 1, 0], [2, 0, 0], [8, 0, 0], [7, 127, 127]]) assert.equal(await map.tile(z, x, y), null);
  }
  await assert.rejects(F.MapFile.open(new Blob(['PMTiles']), 'x'), /not a map/);
  await assert.rejects(F.MapFile.open(new Blob([Buffer.alloc(200)]), 'x'), /not a map/);

  // Conversations: the newer of two whole files, names, channels, both versions.
  const old = file('MSCH', 2, 4, bytes(id(1), message(1, 3, id(7), 'old', 5)));
  const body = bytes(id(1), message(0, 0, id(7), 'Hi Sam', 1798301040), message(1, 3, id(7), 'Grüße', 1798301100), message(0, 0, Buffer.alloc(16, 255), 'Ann: all', 0));
  const now = file('MSCH', 2, 5, body);
  const names = file('MSID', 1, 1, bytes([8], 'contacts', [90, 0], 'xx', card(7, 'Alex'), Buffer.alloc(40)));
  let all = F.conversations([now, old], [names]);
  assert.deepEqual(all.map(c => c.name), ['Everyone', 'Alex']);
  assert.deepEqual(all[1].messages, [{ out: false, state: 'received', when: 1798301040, text: 'Hi Sam' }, { out: true, state: 'delivered', when: 1798301100, text: 'Grüße' }]);
  assert.equal(F.conversations([old, now], [])[1].name, 'Contact 070707');
  const damaged = Uint8Array.from(now);
  damaged[30] ^= 1;
  assert.equal(F.conversations([damaged, old], [names])[0].messages[0].text, 'old');
  assert.equal(F.conversations([damaged], []), null);
  all = F.conversations([file('MSCH', 1, 1, bytes(id(1), message(0, 0, id(7), 'first', undefined)))], [names]);
  assert.ok(all[0].messages[0].text === 'first' && all[0].messages[0].when === 0);
  assert.throws(() => F.conversations([file('MSCH', 3, 1, body)], []), /newer/);
  assert.throws(() => F.conversations([file('MSCH', 2, 1, body.subarray(0, 60))], []), /damaged/);
  assert.deepEqual(['12310911.GPX', '12310911.GP2', 'North America.pmtiles', 'CHATS0.DAT', 'ident1.dat', 'README.TXT', 'photo.jpg'].map(F.kind), ['route', 'route', 'map', 'chats', 'names', '', '']);
  console.log('device files: passed');
})().catch(e => { console.error(e); process.exit(1); });
