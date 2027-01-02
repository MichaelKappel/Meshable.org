// Turns map data into a map file for a Meshable device (v0.1.255): reads vector
// tiles in the OpenMapTiles layout, draws them in the few clear colours a small
// screen needs, and writes PNG tiles into one PMTiles file. No page and no
// network in here; map-maker.js has those.
(() => {
  'use strict';
  const TILE = 256, CANVAS = 512, DEEPEST = 14;

  // ---- places on the web's map -------------------------------------------------
  const lonToX = lon => (lon + 180) / 360;
  const latToY = lat => {
    const s = Math.sin(Math.max(-85.0511, Math.min(85.0511, lat)) * Math.PI / 180);
    return 0.5 - Math.log((1 + s) / (1 - s)) / (4 * Math.PI);
  };
  const xToLon = x => x * 360 - 180;
  const yToLat = y => Math.atan(Math.sinh(Math.PI * (1 - 2 * y))) * 180 / Math.PI;

  // The number of a tile along the Hilbert curve, by the PMTiles specification.
  function tileNumber(z, x, y) {
    let n = (4 ** z - 1) / 3;
    for (let s = 2 ** z / 2; s >= 1; s /= 2) {
      const rx = Math.floor(x / s) % 2, ry = Math.floor(y / s) % 2;
      n += s * s * ((3 * rx) ^ ry);
      x %= s;
      y %= s;
      if (!ry) {
        if (rx) { x = s - 1 - x; y = s - 1 - y; }
        [x, y] = [y, x];
      }
    }
    return n;
  }

  // ---- vector tiles (Mapbox Vector Tile 2.1) ------------------------------------
  class Reader {
    constructor(bytes, at = 0, end = bytes.length) { this.b = bytes; this.at = at; this.end = end; }
    number() {
      let v = 0, scale = 1;
      for (let i = 0; i < 10; ++i) {
        if (this.at >= this.end) throw new Error('This map tile ends too early.');
        const byte = this.b[this.at++];
        v += (byte & 127) * scale;
        if (byte < 128) return v;
        scale *= 128;
      }
      throw new Error('This map tile is damaged.');
    }
    // Calls visit(field, wire, value or Reader) for every field.
    fields(visit) {
      while (this.at < this.end) {
        const key = this.number(), field = Math.floor(key / 8), wire = key % 8;
        if (wire === 0) visit(field, wire, this.number());
        else {
          const n = wire === 2 ? this.number() : wire === 5 ? 4 : wire === 1 ? 8 : -1;
          if (n < 0 || this.at + n > this.end) throw new Error('This map tile is damaged.');
          visit(field, wire, new Reader(this.b, this.at, this.at + n));
          this.at += n;
        }
      }
    }
    text() { return new TextDecoder().decode(this.b.subarray(this.at, this.end)); }
    packed() { const v = []; while (this.at < this.end) v.push(this.number()); return v; }
  }
  const signed = v => v % 2 ? -(v + 1) / 2 : v / 2;
  function value(r) {
    let v = null;
    r.fields((field, wire, x) => {
      if (field === 1) v = x.text();
      else if (wire === 0) v = field === 7 ? x !== 0 : field === 6 ? signed(x) : x;
      else {
        const d = new DataView(x.b.buffer, x.b.byteOffset + x.at, x.end - x.at);
        v = field === 2 ? d.getFloat32(0, true) : d.getFloat64(0, true);
      }
    });
    return v;
  }
  // Parts of a line or an area, as lists of x, y in the tile's own units.
  function shape(r) {
    const parts = [], g = r.packed();
    let x = 0, y = 0, part = null;
    for (let i = 0; i < g.length;) {
      const command = g[i] % 8, count = Math.floor(g[i++] / 8);
      if (command === 7) continue;
      for (let k = 0; k < count && i + 1 < g.length; ++k) {
        x += signed(g[i++]);
        y += signed(g[i++]);
        if (command === 1) parts.push(part = []);
        if (part) part.push(x, y);
      }
    }
    return parts;
  }
  // { layer: { extent, features: [{ kind, tags, parts() }] } }
  function readTile(bytes) {
    const layers = {};
    new Reader(bytes).fields((field, wire, r) => {
      if (field !== 3 || wire !== 2) return;
      const layer = { name: '', extent: 4096, features: [] }, keys = [], values = [], raw = [];
      r.fields((f, w, x) => {
        if (f === 1) layer.name = x.text();
        else if (f === 2) raw.push(x);
        else if (f === 3) keys.push(x.text());
        else if (f === 4) values.push(value(x));
        else if (f === 5) layer.extent = x;
      });
      for (const f of raw) {
        const feature = { kind: 0, tags: {}, parts: () => [] };
        f.fields((n, w, x) => {
          if (n === 2) {
            const t = x.packed();
            for (let i = 0; i + 1 < t.length; i += 2) feature.tags[keys[t[i]]] = values[t[i + 1]];
          } else if (n === 3) feature.kind = x;
          else if (n === 4) { const at = x.at; feature.parts = () => { x.at = at; return shape(x); }; }
        });
        layer.features.push(feature);
      }
      layers[layer.name] = layer;
    });
    return layers;
  }

  // ---- colours --------------------------------------------------------------------
  const STYLES = {
    dark: {
      land: '#101a22', town: '#18252f', wood: '#143629', grass: '#1a4433', field: '#17251f', sand: '#3a3526',
      ice: '#33505f', water: '#1c587a', river: '#2a7299', building: '#2e3f4c', edge: '#0a1016',
      motorway: '#f58b5c', main: '#f3c25b', road: '#c4ccd2', street: '#74879a', path: '#8fae6e', rail: '#9a8fb5',
      border: '#c79be0', text: '#eef4f6', small: '#a9bcc8', wet: '#8fd0f0',
    },
    light: {
      land: '#f7f4ec', town: '#ebe7de', wood: '#b9dba7', grass: '#d2ebbf', field: '#eef0d8', sand: '#f0e2b6',
      ice: '#e2f2fa', water: '#8fc4e8', river: '#6aaddb', building: '#d3ccc0', edge: '#9b9486',
      motorway: '#e8743b', main: '#f0b429', road: '#ffffff', street: '#ffffff', path: '#7d9a55', rail: '#8a7aa8',
      border: '#a05cc0', text: '#1b242a', small: '#4d5b66', wet: '#1f6f9f',
    },
  };
  const rgb = hex => [1, 3, 5].map(i => parseInt(hex.slice(i, i + 2), 16));
  const mix = (a, b, w) => a.map((v, i) => Math.round(v + (b[i] - v) * w));
  // The colours themselves and the steps between those that meet: soft edges
  // stay soft, and a tile needs one byte a pixel.
  function palette(style) {
    const s = STYLES[style], out = [];
    const add = c => { if (out.length < 256 && !out.some(o => o.every((v, i) => v === c[i]))) out.push(c); };
    Object.values(s).forEach(c => add(rgb(c)));
    const under = ['land', 'town', 'wood', 'grass', 'water', 'building', 'edge', 'field'];
    const over = ['motorway', 'main', 'road', 'street', 'path', 'rail', 'text', 'small', 'river', 'edge', 'water',
      'building', 'wood', 'border', 'wet'];
    for (const u of under) for (const o of over) if (u !== o) for (const w of [0.33, 0.66]) add(mix(rgb(s[u]), rgb(s[o]), w));
    return out;
  }
  // Finds the nearest colour, and remembers it for the next pixel like this.
  function indexer(colours) {
    const known = new Int16Array(32768).fill(-1), place = (r, g, b) => (r >> 3) << 10 | (g >> 3) << 5 | b >> 3;
    // The style's own colours stay exactly what they are.
    for (let i = colours.length - 1; i >= 0; --i) known[place(...colours[i])] = i;
    return (r, g, b) => {
      const key = place(r, g, b);
      if (known[key] < 0) {
        let best = 0, least = Infinity;
        colours.forEach((c, i) => {
          const d = 3 * (c[0] - r) ** 2 + 6 * (c[1] - g) ** 2 + (c[2] - b) ** 2;
          if (d < least) { least = d; best = i; }
        });
        known[key] = best;
      }
      return known[key];
    };
  }

  // ---- drawing ----------------------------------------------------------------------
  const LAND = { wood: 'wood', forest: 'wood', grass: 'grass', farmland: 'field', sand: 'sand', ice: 'ice', wetland: 'wood', rock: 'town' };
  const USE = { residential: 'town', commercial: 'town', industrial: 'town', retail: 'town', school: 'town', university: 'town', hospital: 'town', railway: 'town', military: 'town', suburb: 'town', quarter: 'town', neighbourhood: 'town', cemetery: 'grass', pitch: 'grass', stadium: 'grass', playground: 'grass', zoo: 'grass' };
  // Class: colour, width in pixels at the finest zoom step, first zoom step shown.
  const ROADS = [
    ['path', 'path', 1.4, 13], ['track', 'path', 1.6, 12], ['service', 'street', 1.6, 13], ['pier', 'street', 2, 12],
    ['minor', 'street', 2.8, 11], ['raceway', 'street', 2.6, 12], ['tertiary', 'road', 3.4, 10], ['secondary', 'road', 4.4, 8],
    ['primary', 'main', 5.2, 6], ['trunk', 'main', 5.8, 5], ['motorway', 'motorway', 6.6, 4],
  ];
  const RAILS = new Set(['rail', 'transit']);
  const NAMES = { city: [17, 3], town: [14, 6], village: [12, 10], island: [12, 9], suburb: [11, 11], hamlet: [11, 12], quarter: [10, 12], neighbourhood: [10, 13], locality: [10, 13], isolated_dwelling: [10, 14] };

  // Draws one tile, or with over = 2 the quarter (qx, qy) of one, onto a canvas
  // of 512 x 512. The caller cuts that into four tiles of the device.
  function drawTile(ctx, layers, z, style, over = 1, qx = 0, qy = 0) {
    const s = STYLES[style], thick = over > 1 ? 1.5 : 1;
    const put = (layer, v, q) => v / layer.extent * CANVAS * over - q * CANVAS;
    const outline = (layer, feature, closed) => {
      ctx.beginPath();
      for (const part of feature.parts()) {
        for (let i = 0; i < part.length; i += 2) {
          const x = put(layer, part[i], qx), y = put(layer, part[i + 1], qy);
          if (i) ctx.lineTo(x, y); else ctx.moveTo(x, y);
        }
        if (closed) ctx.closePath();
      }
    };
    const areas = (name, colour) => {
      const layer = layers[name];
      if (layer) for (const f of layer.features) {
        const c = f.kind === 3 && colour(f.tags);
        if (!c) continue;
        outline(layer, f, true);
        ctx.fillStyle = s[c];
        ctx.fill('evenodd');
      }
    };
    const lines = (layer, features, colour, width, dash = []) => {
      ctx.strokeStyle = s[colour];
      ctx.lineWidth = width;
      ctx.setLineDash(dash);
      for (const f of features) { outline(layer, f, false); ctx.stroke(); }
      ctx.setLineDash([]);
    };
    ctx.fillStyle = s.land;
    ctx.fillRect(0, 0, CANVAS, CANVAS);
    ctx.lineJoin = ctx.lineCap = 'round';
    areas('landcover', t => LAND[t.class]);
    areas('landuse', t => USE[t.class]);
    areas('park', () => 'grass');
    areas('water', t => t.brunnel === 'tunnel' ? null : 'water');
    if (layers.waterway) lines(layers.waterway, layers.waterway.features.filter(f => f.tags.brunnel !== 'tunnel'), 'river', (z > 12 ? 1.8 : 1.2) * thick);
    if (layers.aeroway) lines(layers.aeroway, layers.aeroway.features.filter(f => f.kind === 2), 'small', (z > 12 ? 5 : 2) * thick);
    areas('building', () => z > 12 ? 'building' : null);
    const roads = layers.transportation;
    if (roads) {
      // Wide enough to see at every step, and never wider than the towns.
      const width = w => Math.max(1.1, w * Math.min(1, 2 ** ((z - 14) * 0.45))) * thick;
      const of = (name, from) => z >= from ? roads.features.filter(f => f.kind === 2 && f.tags.class === name && f.tags.brunnel !== 'tunnel') : [];
      const rails = z > 9 ? roads.features.filter(f => f.kind === 2 && RAILS.has(f.tags.class) && f.tags.brunnel !== 'tunnel') : [];
      if (z > 11) for (const [name, , w, from] of ROADS) if (w > 2) lines(roads, of(name, from), 'edge', width(w) + 1.6 * thick);
      lines(roads, rails, 'rail', 1.4 * thick, [6, 3]);
      for (const [name, colour, w, from] of ROADS) lines(roads, of(name, from), colour, width(w), colour === 'path' ? [4, 3] : []);
    }
    if (layers.boundary) lines(layers.boundary, layers.boundary.features.filter(f => f.tags.admin_level <= 4 && f.tags.maritime !== 1), 'border', 1.4 * thick, [8, 4, 2, 4]);
    names(ctx, layers, z, s, put, qx, qy, over);
  }
  // Names that fit, the important ones first, and none over another. A name is
  // moved in from the edge: a tile is all that anybody will see of it.
  function names(ctx, layers, z, s, put, qx, qy, over) {
    const taken = [];
    const free = b => b[0] >= 0 && b[1] >= 0 && b[2] <= CANVAS && b[3] <= CANVAS && !taken.some(t => b[0] < t[2] && t[0] < b[2] && b[1] < t[3] && t[1] < b[3]);
    const write = (text, x, y, colour) => {
      ctx.strokeStyle = s.land;
      ctx.lineWidth = 3;
      ctx.strokeText(text, x, y);
      ctx.fillStyle = s[colour];
      ctx.fillText(text, x, y);
    };
    const called = t => t['name:latin'] || t.name || '';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    const points = [];
    for (const [name, colour] of [['place', 'text'], ['water_name', 'wet'], ['mountain_peak', 'small'], ['park', 'small']]) {
      const layer = layers[name];
      if (layer) for (const f of layer.features) {
        const known = name === 'place' ? NAMES[f.tags.class] : [10, name === 'water_name' ? 9 : 12];
        if (f.kind !== 1 || !known || z < known[1] || !called(f.tags)) continue;
        const p = f.parts()[0] || [];
        const x = put(layer, p[0], qx), y = put(layer, p[1], qy);
        if (x >= 0 && y >= 0 && x < CANVAS && y < CANVAS) points.push([known[0], f.tags.rank || 99, x, y, called(f.tags), known[0] > 11 ? colour : colour === 'text' ? 'small' : colour]);
      }
    }
    points.sort((a, b) => b[0] - a[0] || a[1] - b[1]);
    for (const [size, , x, y, text, colour] of points) {
      ctx.font = `600 ${size}px system-ui, "Segoe UI", Roboto, "DejaVu Sans", sans-serif`;
      const w = ctx.measureText(text).width / 2 + 3, h = size / 2 + 3;
      const cx = Math.max(w, Math.min(CANVAS - w, x)), cy = Math.max(h, Math.min(CANVAS - h, y));
      const box = [cx - w, cy - h, cx + w, cy + h];
      if (!free(box)) continue;
      taken.push(box);
      write(text, cx, cy, colour);
    }
    const streets = layers.transportation_name;
    if (!streets || z < DEEPEST) return;
    ctx.font = `500 ${over > 1 ? 11 : 10}px system-ui, "Segoe UI", Roboto, "DejaVu Sans", sans-serif`;
    const done = new Set();
    for (const f of streets.features) {
      const text = called(f.tags);
      if (f.kind !== 2 || !text || done.has(text)) continue;
      const w = ctx.measureText(text).width / 2 + 2;
      // Straight on the longest straight piece that has room for it.
      let best = null;
      for (const part of f.parts()) for (let i = 2; i < part.length; i += 2) {
        const [x0, y0, x1, y1] = [put(streets, part[i - 2], qx), put(streets, part[i - 1], qy), put(streets, part[i], qx), put(streets, part[i + 1], qy)];
        const length = Math.hypot(x1 - x0, y1 - y0);
        if (length > 2 * w && (!best || length > best[0])) best = [length, (x0 + x1) / 2, (y0 + y1) / 2, Math.atan2(y1 - y0, x1 - x0)];
      }
      if (!best) continue;
      let [, x, y, turn] = best;
      if (turn > Math.PI / 2) turn -= Math.PI;
      if (turn < -Math.PI / 2) turn += Math.PI;
      const dx = Math.abs(Math.cos(turn)) * w + 6, dy = Math.abs(Math.sin(turn)) * w + 6;
      const box = [x - dx, y - dy, x + dx, y + dy];
      if (!free(box)) continue;
      taken.push(box);
      done.add(text);
      ctx.save();
      ctx.translate(x, y);
      ctx.rotate(turn);
      write(text, 0, 0, 'text');
      ctx.restore();
    }
  }

  // ---- packing ----------------------------------------------------------------------
  const CRC = Array.from({ length: 256 }, (_, n) => {
    for (let k = 0; k < 8; ++k) n = n & 1 ? 0xedb88320 ^ (n >>> 1) : n >>> 1;
    return n >>> 0;
  });
  const crc = bytes => {
    let c = 0xffffffff;
    for (const b of bytes) c = CRC[(c ^ b) & 255] ^ (c >>> 8);
    return (c ^ 0xffffffff) >>> 0;
  };
  const join = parts => {
    const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
    let at = 0;
    for (const p of parts) { out.set(p, at); at += p.length; }
    return out;
  };
  async function pack(bytes, format) {
    const stream = new Blob([bytes]).stream().pipeThrough(new CompressionStream(format));
    return new Uint8Array(await new Response(stream).arrayBuffer());
  }
  function chunk(name, data) {
    const out = new Uint8Array(12 + data.length), view = new DataView(out.buffer);
    view.setUint32(0, data.length);
    for (let i = 0; i < 4; ++i) out[4 + i] = name.charCodeAt(i);
    out.set(data, 8);
    view.setUint32(8 + data.length, crc(out.subarray(4, 8 + data.length)));
    return out;
  }
  // `pixels`: one byte each, tile after tile the same colours.
  async function png(pixels, colours) {
    const lines = new Uint8Array(TILE * (TILE + 1));
    for (let y = 0; y < TILE; ++y) lines.set(pixels.subarray(y * TILE, (y + 1) * TILE), y * (TILE + 1) + 1);
    const head = new Uint8Array(13), view = new DataView(head.buffer);
    view.setUint32(0, TILE);
    view.setUint32(4, TILE);
    head[8] = 8;
    head[9] = 3;
    return join([new Uint8Array([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', head),
      chunk('PLTE', new Uint8Array(colours.flat())), chunk('IDAT', await pack(lines, 'deflate')), chunk('IEND', new Uint8Array(0))]);
  }

  // Collects tiles and puts them into one PMTiles file (version 3).
  class Archive {
    // `kinds`: not in the order of the curve; lists packed with gzip; tiles as they
    // are (1) or packed (2); pictures (2) or street data (1).
    constructor(bounds, about = {}, kinds = [0, 2, 1, 2]) { this.bounds = bounds; this.about = about; this.kinds = kinds; this.tiles = new Map(); this.kept = new Map(); this.data = []; this.size = 0; }
    // The same picture, open water say, is kept once.
    add(z, x, y, bytes) {
      const key = bytes.length + ':' + crc(bytes);
      if (!this.kept.has(key)) {
        this.kept.set(key, this.size);
        this.data.push(bytes);
        this.size += bytes.length;
      }
      this.tiles.set(tileNumber(z, x, y), { z, at: this.kept.get(key), size: bytes.length });
    }
    static directory(entries) {
      const out = [];
      const number = v => { while (v > 127) { out.push(v % 128 + 128); v = Math.floor(v / 128); } out.push(v); };
      number(entries.length);
      let last = 0;
      for (const e of entries) { number(e.id - last); last = e.id; }
      for (const e of entries) number(e.run);
      for (const e of entries) number(e.size);
      entries.forEach((e, i) => number(i && e.at === entries[i - 1].at + entries[i - 1].size ? 0 : e.at + 1));
      return pack(new Uint8Array(out), 'gzip');
    }
    async finish(perLeaf = 1024) {
      const entries = [];
      for (const id of [...this.tiles.keys()].sort((a, b) => a - b)) {
        const t = this.tiles.get(id), e = entries[entries.length - 1];
        if (e && e.at === t.at && e.id + e.run === id) ++e.run;
        else entries.push({ id, run: 1, size: t.size, at: t.at });
      }
      const leaves = [], root = [];
      let leafSize = 0;
      if (entries.length > perLeaf) for (let i = 0; i < entries.length; i += perLeaf) {
        const d = await Archive.directory(entries.slice(i, i + perLeaf));
        root.push({ id: entries[i].id, run: 0, size: d.length, at: leafSize });
        leaves.push(d);
        leafSize += d.length;
      }
      const first = await Archive.directory(root.length ? root : entries);
      const meta = await pack(new TextEncoder().encode(JSON.stringify(this.about)), 'gzip');
      const zooms = [...this.tiles.values()].map(t => t.z);
      const least = zooms.reduce((a, b) => Math.min(a, b), 30), most = zooms.reduce((a, b) => Math.max(a, b), 0);
      const head = new Uint8Array(127), view = new DataView(head.buffer);
      'PMTiles'.split('').forEach((c, i) => { head[i] = c.charCodeAt(0); });
      head[7] = 3;
      const at = [127, first.length, 127 + first.length, meta.length, 127 + first.length + meta.length, leafSize,
        127 + first.length + meta.length + leafSize, this.size, this.tiles.size, entries.length, this.data.length];
      at.forEach((v, i) => view.setBigUint64(8 + 8 * i, BigInt(v), true));
      head.set([...this.kinds, least, most], 96);
      const [west, south, east, north] = this.bounds;
      [west, south, east, north].forEach((v, i) => view.setInt32(102 + 4 * i, Math.round(v * 1e7), true));
      head[118] = Math.min(most, Math.max(least, 12));
      view.setInt32(119, Math.round((west + east) / 2 * 1e7), true);
      view.setInt32(123, Math.round((south + north) / 2 * 1e7), true);
      return [head, first, meta, ...leaves, ...this.data];
    }
  }

  // ---- street data as the device itself saves it (v0.1.269) -----------------------------
  // Firmware: map/street_loader.hpp. The tiles stay as they came; the device draws them.
  const STREETS = {
    kinds: [0, 2, 2, 1], from: 8,
    about: name => ({
      name, type: 'baselayer', format: 'pbf', attribution: 'OpenFreeMap © OpenMapTiles Data from OpenStreetMap',
      vector_layers: ['landcover', 'landuse', 'park', 'water', 'waterway', 'building', 'transportation', 'boundary', 'place', 'transportation_name', 'poi']
        .map(id => ({ id, fields: {} })),
    }),
  };
  // The town that gives a map its name: the nearest, where a large one may be farther away.
  const LARGE = { city: 5, town: 2.5, village: 1, hamlet: 0.4 };
  function nearest(layers, job, lat, lon, best) {
    const places = layers.place, n = 2 ** job.z;
    for (const f of places ? places.features : []) {
      const name = f.tags['name:latin'] || f.tags.name, large = LARGE[f.tags.class], p = large && name && f.parts()[0];
      if (!p) continue;
      const off = Math.hypot((job.x + p[0] / places.extent) / n - lonToX(lon), (job.y + p[1] / places.extent) / n - latToY(lat)) / large;
      if (!best || off < best.off) best = { name, off };
    }
    return best;
  }
  // As plain letters, for a file's name.
  const spelled = name => name.normalize('NFKD').replace(/[\u0300-\u036f]/g, '').replace(/ß/g, 'ss').replace(/[øØ]/g, 'o').replace(/[^A-Za-z0-9 .()-]/g, '').trim();

  // ---- how much an area is -----------------------------------------------------------
  // A square of `km` around a place, and the tiles for the device's zoom steps
  // `from` to `to`. The data ends at step 14; one tile of it is four of ours.
  function plan(lat, lon, km, from, to) {
    const half = km / 2, dLat = half / 111.32, dLon = Math.min(179, dLat / Math.max(0.05, Math.cos(lat * Math.PI / 180)));
    const bounds = [Math.max(-180, lon - dLon), Math.max(-85, lat - dLat), Math.min(180, lon + dLon), Math.min(85, lat + dLat)];
    const jobs = [];
    for (let z = Math.min(from - 1, DEEPEST); z <= Math.min(to - 1, DEEPEST); ++z) {
      const n = 2 ** z, last = n - 1;
      const x0 = Math.floor(lonToX(bounds[0]) * n), x1 = Math.min(last, Math.floor(lonToX(bounds[2]) * n));
      const y0 = Math.floor(latToY(bounds[3]) * n), y1 = Math.min(last, Math.floor(latToY(bounds[1]) * n));
      for (let y = y0; y <= y1; ++y) for (let x = x0; x <= x1; ++x) jobs.push({ z, x, y });
    }
    const deepest = jobs.filter(j => j.z === DEEPEST).length;
    return { bounds, jobs, tiles: jobs.length * 4 + (to > DEEPEST + 1 ? deepest * 16 : 0), finer: to > DEEPEST + 1 };
  }

  // ---- a map on a page that can be moved: map-maker.js and device-files.js ------------
  // `visit(z, x, y, left, top)` for every tile that shows; `at` is where the middle is.
  function visible(view, at, zoom, visit) {
    const z = zoom - 1, n = 2 ** z, side = n * CANVAS;
    const left = Math.round(at.x * side - view.width / 2), top = Math.round(at.y * side - view.height / 2);
    for (let y = Math.max(0, Math.floor(top / CANVAS)); y < n && y * CANVAS < top + view.height; ++y)
      for (let x = Math.floor(left / CANVAS); x * CANVAS < left + view.width; ++x) visit(z, ((x % n) + n) % n, y, x * CANVAS - left, y * CANVAS - top);
    return { side, left, top };
  }
  function moved(at, zoom, dx, dy) {
    const side = 2 ** (zoom - 1) * CANVAS;
    return { x: ((at.x + dx / side) % 1 + 1) % 1, y: Math.max(0.02, Math.min(0.98, at.y + dy / side)) };
  }
  // The hand, the wheel's double press and the keys.
  function handle(view, move, nearer) {
    let held = null;
    view.addEventListener('pointerdown', e => { held = [e.clientX, e.clientY]; view.setPointerCapture(e.pointerId); });
    view.addEventListener('pointermove', e => {
      if (!held) return;
      const scale = view.width / view.getBoundingClientRect().width;
      move((held[0] - e.clientX) * scale, (held[1] - e.clientY) * scale);
      held = [e.clientX, e.clientY];
    });
    for (const end of ['pointerup', 'pointercancel']) view.addEventListener(end, () => { held = null; });
    view.addEventListener('dblclick', () => nearer(1));
    view.addEventListener('keydown', e => {
      const step = { ArrowLeft: [-80, 0], ArrowRight: [80, 0], ArrowUp: [0, -80], ArrowDown: [0, 80] }[e.key];
      if (step) { e.preventDefault(); move(step[0], step[1]); }
      if (e.key === '+' || e.key === '=') nearer(1);
      if (e.key === '-') nearer(-1);
    });
  }

  globalThis.MeshableMap = { visible, moved, handle, TILE, CANVAS, DEEPEST, STYLES, lonToX, latToY, xToLon, yToLat, tileNumber, readTile, palette, indexer, drawTile, png, Archive, plan, join, pack, STREETS, nearest, spelled };
})();
