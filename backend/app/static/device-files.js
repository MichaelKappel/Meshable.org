// Opens the files of Meshable devices in this browser (v0.1.264): routes, maps
// and conversations from a memory card, or routes from a tracker that is plugged
// in and shows itself as a drive. Everything is read here and only read: no
// request leaves this page for any of it, and nothing is written.
(() => {
  'use strict';
  const M = globalThis.MeshableMap;
  const EARTH = 6371008.8, rad = d => d * Math.PI / 180;
  function metres(a, b) {
    const h = Math.sin(rad(b.lat - a.lat) / 2) ** 2 + Math.cos(rad(a.lat)) * Math.cos(rad(b.lat)) * Math.sin(rad(b.lon - a.lon) / 2) ** 2;
    return 2 * EARTH * Math.asin(Math.min(1, Math.sqrt(h)));
  }

  // ---- a route -------------------------------------------------------------------
  const plain = t => t.replace(/<!\[CDATA\[([\s\S]*?)\]\]>/g, '$1').replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&quot;/g, '"').replace(/&apos;/g, "'").replace(/&amp;/g, '&').trim();
  // { name, parts: [[{ lat, lon, when }]], length, from, to, places }, or null.
  function route(text, file = '') {
    const parts = [[]], tag = /<(\/?)([a-z:]*?)(trkseg|rte|trkpt|rtept)\b([^>]*?)(\/?)>/gi;
    for (let m; (m = tag.exec(text));) {
      if (m[1]) continue;
      if (/^(trkseg|rte)$/i.test(m[3])) { if (parts[parts.length - 1].length) parts.push([]); continue; }
      const value = n => { const v = new RegExp('\\b' + n + '\\s*=\\s*["\']\\s*([-+0-9.eE]+)').exec(m[4]); return v ? Number(v[1]) : NaN; };
      const p = { lat: value('lat'), lon: value('lon'), when: 0 };
      if (!(Math.abs(p.lat) <= 90 && Math.abs(p.lon) <= 180)) continue;
      if (!m[5]) {
        const end = text.indexOf('</' + m[2] + m[3], tag.lastIndex), time = /<[a-z:]*time>\s*([^<]+?)\s*</i.exec(end < 0 ? '' : text.slice(tag.lastIndex, end));
        if (time) p.when = Date.parse(time[1]) / 1000 || 0;
      }
      parts[parts.length - 1].push(p);
    }
    const whole = parts.filter(p => p.length), all = whole.flat();
    if (!all.length) return null;
    const named = /<(?:trk|rte|metadata)\b[^>]*>\s*<name>([\s\S]*?)<\/name>/i.exec(text), times = all.map(p => p.when).filter(Boolean);
    return {
      name: named && plain(named[1]) || file.replace(/\.gpx$/i, '') || 'Route', parts: whole, places: all.length,
      length: whole.reduce((sum, p) => sum + p.slice(1).reduce((s, q, i) => s + metres(p[i], q), 0), 0),
      from: times.length ? times.reduce((a, b) => Math.min(a, b)) : 0, to: times.length ? times.reduce((a, b) => Math.max(a, b)) : 0,
    };
  }

  // ---- a map: PMTiles, version 3 ----------------------------------------------------
  async function unpack(bytes) {
    const stream = new Blob([bytes]).stream().pipeThrough(new DecompressionStream('gzip'));
    return new Uint8Array(await new Response(stream).arrayBuffer());
  }
  class MapFile {
    static async open(blob, name) {
      const map = new MapFile(), head = new Uint8Array(await blob.slice(0, 127).arrayBuffer()), view = new DataView(head.buffer);
      if (head.length < 127 || String.fromCharCode(...head.subarray(0, 7)) !== 'PMTiles' || head[7] !== 3) throw new Error('is not a map this page can read');
      const at = i => Number(view.getBigUint64(8 + 8 * i, true));
      Object.assign(map, { blob, name, folders: new Map(), root: [at(0), at(1)], leaves: at(4), data: at(6), packed: [head[97], head[98]], kind: head[99], least: head[100], most: head[101] });
      if (![1, 2].includes(map.packed[0]) || ![1, 2].includes(map.packed[1]) || ![1, 2, 3, 4].includes(map.kind)) throw new Error('is a map of a kind this page cannot read');
      map.bounds = [0, 1, 2, 3].map(i => view.getInt32(102 + 4 * i, true) / 1e7);
      return map;
    }
    async part(from, size, packed) {
      const bytes = new Uint8Array(await this.blob.slice(from, from + size).arrayBuffer());
      if (bytes.length !== size) throw new Error('ends too early');
      return packed === 2 ? unpack(bytes) : bytes;
    }
    folder(from, size) {
      if (!this.folders.has(from)) this.folders.set(from, this.part(from, size, this.packed[0]).then(b => {
        let i = 0;
        const number = () => { let v = 0, scale = 1, c; do { if (i >= b.length) throw new Error('is damaged'); c = b[i++]; v += (c & 127) * scale; scale *= 128; } while (c > 127); return v; };
        const n = number(), out = Array.from({ length: n }, () => ({}));
        let id = 0;
        for (const e of out) e.id = id += number();
        for (const e of out) e.run = number();
        for (const e of out) e.size = number();
        out.forEach((e, k) => { const v = number(); e.at = v ? v - 1 : out[k - 1].at + out[k - 1].size; });
        return out;
      }));
      return this.folders.get(from);
    }
    // The bytes of a tile, or null.
    async tile(z, x, y) {
      if (z < this.least || z > this.most) return null;
      const id = M.tileNumber(z, x, y);
      let [from, size] = this.root;
      for (let depth = 0; depth < 4; ++depth) {
        const rows = await this.folder(from, size);
        let lo = 0, hi = rows.length;
        while (lo < hi) { const mid = (lo + hi) >> 1; if (rows[mid].id <= id) lo = mid + 1; else hi = mid; }
        const e = rows[lo - 1];
        if (!e) return null;
        if (e.run) return id < e.id + e.run ? this.part(this.data + e.at, e.size, this.packed[1]) : null;
        [from, size] = [this.leaves + e.at, e.size];
      }
      return null;
    }
  }

  // ---- conversations: chat_file.hpp and the names in the identity beside them ----------
  const TABLE = Uint32Array.from({ length: 256 }, (_, n) => { for (let k = 0; k < 8; ++k) n = n & 1 ? 0xedb88320 ^ n >>> 1 : n >>> 1; return n; });
  const sum = b => { let c = ~0; for (const v of b) c = TABLE[(c ^ v) & 255] ^ c >>> 8; return ~c >>> 0; };
  function whole(bytes, magic) {
    const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.length);
    if (bytes.length < 20 || String.fromCharCode(...bytes.subarray(0, 4)) !== magic) return null;
    const n = view.getUint32(12, true);
    if (n !== bytes.length - 20 || sum(bytes.subarray(0, 16 + n)) !== view.getUint32(16 + n, true)) return null;
    return { version: bytes[4], round: view.getUint32(8, true), body: bytes.subarray(16, 16 + n) };
  }
  const newest = (files, magic) => files.map(f => whole(f, magic)).filter(Boolean).sort((a, b) => b.round - a.round)[0] || null;
  const hex = b => Array.from(b, v => v.toString(16).padStart(2, '0')).join('');
  // Names of contacts, by their number. Nothing else of the identity is looked at.
  function names(files) {
    const out = new Map(), f = newest(files, 'MSID');
    if (f) for (let i = 0, b = f.body; i + 25 < b.length; ++i) {
      if (b[i] !== 77 || b[i + 1] !== 67 || b[i + 3] !== 0) continue;  // a card: "MC", its version, 0
      const n = b[i + 24], name = b.subarray(i + 25, i + 25 + n);
      if (n && n < 40 && name.length === n && name.every(c => c > 31)) out.set(hex(b.subarray(i + 4, i + 20)), new TextDecoder().decode(name));
    }
    return out;
  }
  // [{ who, name, messages: [{ out, state, when, text }] }], the latest first; null: none.
  function conversations(chatFiles, identityFiles) {
    const f = newest(chatFiles, 'MSCH');
    if (!f) return null;
    if (f.version > 2) throw new Error('are from a newer version than this page knows');
    const b = f.body, view = new DataView(b.buffer, b.byteOffset, b.length), known = names(identityFiles), by = new Map(), head = f.version > 1 ? 36 : 32;
    let latest = 0;
    for (let i = 16; i < b.length;) {
      if (i + head > b.length) throw new Error('are damaged');
      const n = b[i + head - 1], who = hex(b.subarray(i + head - 17, i + head - 1)), text = b.subarray(i + head, i + head + n);
      if (!n || text.length !== n) throw new Error('are damaged');
      if (!by.has(who)) by.set(who, { who, messages: [] });
      const c = by.get(who);
      c.last = ++latest;
      c.name = known.get(who) || (who === 'f'.repeat(32) ? 'Everyone' : /^f{30}/.test(who) ? 'A channel' : 'Contact ' + who.slice(0, 6));
      c.messages.push({ out: Boolean(b[i] & 1), state: ['received', 'on its way', 'sent', 'delivered', 'failed'][b[i + 1]] || '', when: f.version > 1 ? view.getUint32(i + 15, true) : 0, text: new TextDecoder().decode(text) });
      i += head + n;
    }
    return [...by.values()].sort((a, c) => c.last - a.last);
  }

  // What a file is, by its name: 'route', 'map', 'chats', 'names' or ''.
  const kind = name => /\.gpx$/i.test(name) || /\.gp\d$/i.test(name) ? 'route' : /\.pmtiles$/i.test(name) ? 'map' : /^chats[01]\.dat$/i.test(name) ? 'chats' : /^ident[01]\.dat$/i.test(name) ? 'names' : '';
  const far = m => { const miles = m / 1609.344; return `${miles < 10 ? miles.toFixed(1) : Math.round(miles)} miles (${m < 9950 ? (m / 1000).toFixed(1) : Math.round(m / 1000)} km)`; };
  const long = s => { const m = Math.round(s / 60); return m < 60 ? `${m} min` : `${Math.floor(m / 60)} h ${m % 60} min`; };
  globalThis.MeshableFiles = { route, MapFile, conversations, names, kind, metres, far, long, sum };

  // ---- the page -----------------------------------------------------------------------------
  const find = id => globalThis.document && document.getElementById(id), view = find('files-view');
  if (!view || !M) return;
  const COLOURS = ['#e0218a', '#1557d6', '#b34700', '#6a1fc2', '#00796b', '#c00020'];
  const say = text => { find('files-status').textContent = text; };
  const when = t => t ? new Date(t * 1000).toLocaleString([], { dateStyle: 'medium', timeStyle: 'short' }) : 'time not known';
  let routes = [], maps = [], centre = { x: 0.25, y: 0.37 }, zoom = 3, moment = null;
  const drawn = new Map();

  function picture(z, x, y) {
    const key = `${z}/${x}/${y}`;
    if (drawn.has(key)) return drawn.get(key);
    drawn.set(key, null);
    (async () => {
      for (const map of [...maps].sort((a, b) => b.most - a.most)) {
        const step = Math.min(z, map.most), down = z - step, bytes = await map.tile(step, x >> down, y >> down);
        if (!bytes) continue;
        const c = document.createElement('canvas');
        c.width = c.height = M.CANVAS;
        const ctx = c.getContext('2d'), n = 2 ** down, qx = x % n, qy = y % n;
        if (map.kind === 1) M.drawTile(ctx, M.readTile(bytes), step, 'light', n, qx, qy);
        else {
          const image = await createImageBitmap(new Blob([bytes])), side = image.width / n;
          ctx.imageSmoothingEnabled = !down;
          ctx.drawImage(image, qx * side, qy * side, side, side, 0, 0, M.CANVAS, M.CANVAS);
        }
        drawn.set(key, c);
        if (drawn.size > 150) drawn.delete(drawn.keys().next().value);
        look();
        return;
      }
    })().catch(e => say('A piece of the map ' + e.message + '.'));
    return null;
  }
  function look() {
    const ctx = view.getContext('2d');
    ctx.fillStyle = M.STYLES.light.land;
    ctx.fillRect(0, 0, view.width, view.height);
    const { side, left, top } = M.visible(view, centre, zoom, (z, x, y, atX, atY) => {
      const p = maps.length && picture(z, x, y);
      if (p) ctx.drawImage(p, atX, atY);
    });
    const at = p => [M.lonToX(p.lon) * side - left, M.latToY(p.lat) * side - top];
    const dot = (p, size, fill) => { ctx.beginPath(); ctx.arc(...at(p), size, 0, 2 * Math.PI); ctx.fillStyle = fill; ctx.fill(); ctx.lineWidth = 2; ctx.strokeStyle = '#fff'; ctx.stroke(); };
    ctx.lineJoin = ctx.lineCap = 'round';
    for (const r of routes.filter(q => q.shown)) {
      for (const [width, colour] of [[7, '#ffffff'], [4, r.colour]]) for (const part of r.parts) {
        ctx.beginPath();
        part.forEach((p, i) => { const q = at(p); if (i) ctx.lineTo(...q); else ctx.moveTo(...q); });
        ctx.lineWidth = width;
        ctx.strokeStyle = colour;
        ctx.stroke();
      }
      const all = r.parts.flat();
      dot(all[0], 6, '#ffffff');
      dot(all[all.length - 1], 7, r.colour);
    }
    if (moment) dot(moment, 9, '#ffc34a');
    const across = 40075016.7 * Math.cos(rad(M.yToLat(centre.y))) / side * view.width;
    find('files-scale').textContent = `About ${far(across)} across.`;
  }
  // So that all of it can be seen.
  function fit(points) {
    const x = points.map(p => M.lonToX(p.lon)), y = points.map(p => M.latToY(p.lat));
    const least = v => v.reduce((a, b) => Math.min(a, b)), most = v => v.reduce((a, b) => Math.max(a, b));
    const west = least(x), east = most(x), north = least(y), south = most(y);
    centre = { x: (west + east) / 2, y: (north + south) / 2 };
    const need = Math.max((east - west) / (view.width * 0.8), (south - north) / (view.height * 0.8), 1e-9);
    zoom = Math.max(2, Math.min(18, 1 + Math.floor(Math.log2(1 / (need * M.CANVAS)))));
    look();
  }
  const make = (tag, text, kids = []) => { const e = document.createElement(tag); if (text) e.textContent = text; e.append(...kids); return e; };
  function choose(r) {
    moment = null;
    const all = r.parts.flat(), slide = find('files-slide');
    find('files-when').hidden = all.length < 2;
    slide.max = all.length - 1;
    slide.value = all.length - 1;
    slide.oninput = () => { moment = all[Number(slide.value)]; find('files-moment').textContent = when(moment.when); look(); };
    find('files-moment').textContent = when(all[all.length - 1].when);
    fit(all);
  }
  function list() {
    find('files-found').hidden = false;
    find('files-map').hidden = !routes.length && !maps.length;
    find('files-routes').replaceChildren(...routes.map(r => {
      const box = document.createElement('input');
      box.type = 'checkbox';
      box.checked = r.shown;
      box.addEventListener('change', () => { r.shown = box.checked; if (box.checked) choose(r); else look(); });
      const mark = make('span');
      mark.className = 'file-colour';
      mark.style.background = r.colour;
      return make('li', '', [make('label', '', [box, ' ', mark, ' ', make('strong', r.name)]), make('span', `${when(r.from)}, ${far(r.length)}${r.to > r.from ? ', ' + long(r.to - r.from) : ''}, ${r.places.toLocaleString()} places`)]);
    }));
    find('files-maps').replaceChildren(...maps.map(m => {
      const go = make('button', 'Show');
      go.type = 'button';
      go.className = 'secondary';
      go.addEventListener('click', () => fit([{ lon: m.bounds[0], lat: m.bounds[1] }, { lon: m.bounds[2], lat: m.bounds[3] }]));
      return make('li', '', [make('strong', m.name), ' ', go]);
    }));
    find('files-no-routes').hidden = Boolean(routes.length);
    find('files-no-maps').hidden = Boolean(maps.length);
  }
  function talk(all) {
    find('files-chats').hidden = !all.length;
    find('files-talk').replaceChildren(...all.map(c => make('details', '', [make('summary', `${c.name}: ${c.messages.length} ${c.messages.length === 1 ? 'message' : 'messages'}`), make('ol', '', c.messages.map(m => {
      const li = make('li', '', [make('p', m.text), make('span', [m.out ? 'You' : c.name, m.when && when(m.when), m.out && m.state].filter(Boolean).join(', '))]);
      li.className = m.out ? 'mine' : 'theirs';
      return li;
    }))])));
  }
  async function take(files) {
    say('Reading...');
    const wrong = [], chats = [], identities = [];
    let routesBefore = routes.length, mapsBefore = maps.length;
    for (const f of files) {
      const k = kind(f.name);
      try {
        if (k === 'route') {
          if (f.size > 50e6) throw new Error('is too large for this page');
          const r = route(await f.text(), f.name);
          if (r) routes.push(Object.assign(r, { shown: false }));
          else wrong.push(f.name + ' has no places in it');
        } else if (k === 'map') maps.push(await MapFile.open(f, f.name.replace(/\.pmtiles$/i, '')));
        else if (k === 'chats') chats.push(new Uint8Array(await f.arrayBuffer()));
        else if (k === 'names') identities.push(new Uint8Array(await f.arrayBuffer()));
      } catch (e) { wrong.push(f.name + ' ' + e.message); }
    }
    let spoken = 0;
    if (chats.length) try { const all = conversations(chats, identities) || []; spoken = all.length; talk(all); } catch (e) { wrong.push('The conversations ' + e.message); }
    routes.sort((a, b) => b.from - a.from);
    routes.forEach((r, i) => { r.colour = COLOURS[i % COLOURS.length]; });
    drawn.clear();
    routesBefore = routes.length - routesBefore;
    mapsBefore = maps.length - mapsBefore;
    if (routesBefore && !routes.some(r => r.shown)) routes[0].shown = true;
    list();
    if (routesBefore) choose(routes.find(r => r.shown));
    else if (mapsBefore && !routes.length) fit([{ lon: maps[0].bounds[0], lat: maps[0].bounds[1] }, { lon: maps[0].bounds[2], lat: maps[0].bounds[3] }]);
    else look();
    const count = (n, one, many) => n ? [`${n} ${n === 1 ? one : many}`] : [];
    const got = [...count(routesBefore, 'route', 'routes'), ...count(mapsBefore, 'map', 'maps'), ...count(spoken, 'conversation', 'conversations')];
    say([got.length ? 'Opened ' + got.join(', ') + '. Nothing left this computer.' : 'No routes, maps or conversations in what you chose.', ...wrong.map(w => w + '.')].join(' '));
  }
  // A card or a tracker's drive: its files three folders deep, and only those this page knows.
  async function walk(folder, depth = 0) {
    const out = [];
    for await (const [name, entry] of folder.entries()) {
      if (name.startsWith('.')) continue;
      if (entry.kind === 'file') { if (kind(name)) out.push(await entry.getFile()); } else if (depth < 3) out.push(...await walk(entry, depth + 1));
    }
    return out;
  }
  const guard = work => work.catch(e => say(e.name === 'AbortError' ? 'Nothing chosen.' : 'That could not be read. Take the card out, put it in again and retry.'));
  find('files-pick').addEventListener('change', e => guard(take([...e.target.files])));
  find('files-all').addEventListener('change', e => guard(take([...e.target.files])));
  find('files-folder').addEventListener('click', () => {
    if (typeof globalThis.showDirectoryPicker !== 'function') return find('files-all').click();
    return guard(globalThis.showDirectoryPicker({ id: 'meshable-files', mode: 'read' }).then(f => walk(f)).then(take));
  });
  const drop = find('files-drop');
  for (const name of ['dragover', 'drop']) drop.addEventListener(name, e => e.preventDefault());
  drop.addEventListener('drop', e => guard((async () => {
    const entries = await Promise.all([...e.dataTransfer.items].filter(i => i.kind === 'file').map(i => i.getAsFileSystemHandle ? i.getAsFileSystemHandle() : i.getAsFile()));
    const files = [];
    for (const f of entries.filter(Boolean)) if (f.kind === 'directory') files.push(...await walk(f)); else files.push(f.kind === 'file' ? await f.getFile() : f);
    await take(files);
  })()));
  const nearer = by => { zoom = Math.max(2, Math.min(18, zoom + by)); look(); };
  const move = (dx, dy) => { centre = M.moved(centre, zoom, dx, dy); look(); };
  find('files-in').addEventListener('click', () => nearer(1));
  find('files-out').addEventListener('click', () => nearer(-1));
  M.handle(view, move, nearer);
})();
