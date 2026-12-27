'use strict';
// An invented town as vector tiles in the OpenMapTiles layout, for tests and for
// the pictures of the device's map pages. No real place, no real data.
const LAT = 44.4321, LON = -89.1234;
const M = 4096;
const lonToX = lon => (lon + 180) / 360;
const latToY = lat => { const s = Math.sin(lat * Math.PI / 180); return 0.5 - Math.log((1 + s) / (1 - s)) / (4 * Math.PI); };
const X = lonToX(LON), Y = latToY(LAT), U = 1 / 2 ** 14;  // one unit: a tile at zoom 14, about 1.75 km

const varint = v => { const o = []; while (v > 127) { o.push(v % 128 + 128); v = Math.floor(v / 128); } o.push(v); return o; };
const field = (n, wire, body) => [...varint(n * 8 + wire), ...(wire === 2 ? varint(body.length) : []), ...body];
const text = s => [...Buffer.from(s, 'utf8')];
const zig = v => v < 0 ? -v * 2 - 1 : v * 2;

// Everything is given in units around the middle of the town.
const line = (cls, points, more = {}) => ['transportation', 2, { class: cls, ...more }, [points]];
const area = (layer, cls, points) => [layer, 3, { class: cls }, [points]];
const point = (layer, cls, name, x, y, more = {}) => [layer, 1, { class: cls, name, ...more }, [[[x, y]]]];
const river = Array.from({ length: 41 }, (_, i) => { const t = -4 + i * 0.2; return [t, 0.55 + 0.28 * Math.sin(t * 1.7) + 0.08 * t]; });
const world = [
  area('landcover', 'farmland', [[-9, -9], [9, -9], [9, 9], [-9, 9]]),
  area('landcover', 'wood', [[-3.4, -2.2], [-1.5, -2.6], [-0.9, -1.4], [-1.6, -0.8], [-3.1, -0.9]]),
  area('landcover', 'wood', [[1.3, 1.3], [2.9, 1.1], [3.6, 2.3], [2.2, 2.9], [1.2, 2.2]]),
  area('landuse', 'residential', [[-1.25, -0.95], [1.3, -1.0], [1.5, 0.35], [0.7, 0.6], [-1.3, 0.35]]),
  area('landuse', 'industrial', [[1.4, -0.5], [2.1, -0.5], [2.1, 0.1], [1.4, 0.1]]),
  area('park', 'public_park', [[-0.34, -0.42], [0.02, -0.42], [0.02, -0.16], [-0.34, -0.16]]),
  area('water', 'lake', [[-2.6, 1.25], [-1.9, 1.0], [-1.1, 1.2], [-0.95, 1.7], [-1.6, 2.1], [-2.4, 1.9]]),
  ['water', 3, { class: 'river' }, [[...river.map(([x, y]) => [x, y - 0.035]), ...river.map(([x, y]) => [x, y + 0.035]).reverse()]]],
  ['waterway', 2, { class: 'stream', name: 'Mill Brook' }, [[[-1.5, 1.05], [-1.2, 0.6], [-0.9, 0.2]]]],
  line('motorway', [[-6, -1.5], [-2, -1.3], [0.4, -1.45], [3, -1.1], [6, -1.4]]),
  line('primary', [[0.05, -6], [0.05, -1.4], [0.1, -0.1], [0.05, 0.6], [0.3, 1.6], [0.2, 6]]),
  line('secondary', [[-6, 0.1], [-1.4, -0.02], [0.1, -0.1], [1.4, -0.18], [6, -0.4]]),
  line('tertiary', [[-0.9, -1.35], [-0.86, -0.05], [-0.95, 0.9], [-1.8, 2.4]]),
  line('track', [[-2.9, -0.95], [-2.4, -1.6], [-1.7, -2.4]]),
  line('path', [[-0.34, -0.42], [-0.2, -0.3], [0.02, -0.16]]),
  line('path', [[1.3, 1.4], [1.9, 1.8], [2.5, 1.9], [3.3, 2.4]]),
  line('rail', [[-6, -0.75], [-1.2, -0.62], [1.2, -0.7], [2.4, -0.3], [6, 0.3]]),
  ['boundary', 2, { admin_level: 4 }, [[[-6, 2.6], [6, 2.4]]]],
  point('place', 'town', 'Ferrybank', 0.02, -0.28, { rank: 6 }),
  point('place', 'village', 'Oakhollow', -2.9, -0.4, { rank: 9 }),
  point('place', 'suburb', 'Mill End', -0.85, 0.3),
  point('place', 'suburb', 'Station Hill', 0.75, -0.75),
  ['water_name', 1, { class: 'lake', name: 'Heron Lake' }, [[[-1.75, 1.6]]]],
];
for (let i = -7; i <= 8; ++i) {
  const at = i * 0.155;
  if (Math.abs(at) > 0.06) world.push(line('minor', [[at, -0.92], [at + 0.01, 0.32]]));
  if (i > -6 && i < 2) world.push(line('minor', [[-1.15, at], [1.25, at - 0.06]]));
  for (let k = -5; k < 2; ++k) for (const [dx, dy] of [[0.03, 0.03], [0.085, 0.03], [0.03, 0.095], [0.1, 0.1]]) {
    const x = at + dx, y = k * 0.155 + dy;
    if (x > -0.4 && x < 0.05 && y > -0.45 && y < -0.13) continue;
    world.push(area('building', '', [[x, y], [x + 0.032, y], [x + 0.032, y + 0.024], [x, y + 0.024]]));
  }
}
const street = (name, points) => ['transportation_name', 2, { class: 'minor', name }, [points]];
world.push(street('Main Street', [[-0.8, -0.05], [0.1, -0.1], [1.2, -0.17]]), street('River Road', [[0.05, 0.1], [0.05, 0.6]]),
  street('Station Road', [[-0.86, -1.2], [-0.86, -0.4]]), street('Orchard Lane', [[0.31, -0.9], [0.32, 0.2]]));

// One tile of it, as a server would send it.
function town(z, x, y) {
  const n = 2 ** z, layers = new Map();
  for (const [name, kind, tags, parts] of world) {
    if (name === 'building' && z < 13) continue;
    const geometry = [];
    let px = 0, py = 0, near = false;
    for (const part of parts) {
      const points = part.map(([u, v]) => [Math.round(((X + u * U) * n - x) * M), Math.round(((Y + v * U) * n - y) * M)]);
      const xs = points.map(p => p[0]), ys = points.map(p => p[1]);
      near = near || (Math.max(...xs) > -200 && Math.min(...xs) < M + 200 && Math.max(...ys) > -200 && Math.min(...ys) < M + 200);
      points.forEach(([a, b], i) => {
        if (i === 0) geometry.push(1 * 8 + 1);
        if (i === 1) geometry.push((points.length - 1) * 8 + 2);
        geometry.push(zig(a - px), zig(b - py));
        [px, py] = [a, b];
      });
      if (kind === 3) geometry.push(8 + 7);
    }
    if (!near) continue;
    if (!layers.has(name)) layers.set(name, { keys: [], values: [], features: [] });
    const l = layers.get(name), index = [];
    for (const [k, v] of Object.entries(tags)) {
      if (!l.keys.includes(k)) l.keys.push(k);
      if (!l.values.includes(v)) l.values.push(v);
      index.push(l.keys.indexOf(k), l.values.indexOf(v));
    }
    l.features.push(field(2, 2, [...field(2, 2, index.flatMap(varint)), ...field(3, 0, varint(kind)), ...field(4, 2, geometry.flatMap(varint))]));
  }
  const out = [];
  for (const [name, l] of layers) {
    const body = field(1, 2, text(name));
    for (const f of l.features) for (const b of f) body.push(b);
    for (const k of l.keys) body.push(...field(3, 2, text(k)));
    for (const v of l.values) body.push(...field(4, 2, typeof v === 'string' ? field(1, 2, text(v)) : field(5, 0, varint(v))));
    body.push(...field(5, 0, varint(M)), ...field(15, 0, varint(2)));
    for (const b of field(3, 2, body)) out.push(b);
  }
  return Buffer.from(out);
}
module.exports = { town, LAT, LON, U };
if (require.main === module) process.stdout.write(town(...process.argv.slice(2, 5).map(Number)));
