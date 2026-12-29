// The page that makes a map for the device's memory card (v0.1.255). Everything
// happens in this browser: it asks OpenFreeMap for the data of the chosen
// square, draws it (map-tiles.js) and offers one file. Nothing is asked of
// that service before the visitor wants to see the map.
(() => {
  'use strict';
  const M = globalThis.MeshableMap, HOST = 'https://tiles.openfreemap.org/';
  // The service's terms for a download: started by the user, at most so many
  // tiles, bytes and requests at once.
  const LIMITS = { tiles: 3000, bytes: 50e6, together: 4 };
  const find = id => document.getElementById(id);
  const view = find('map-view');
  if (!view || !M) return;
  const say = (id, text) => { find(id).textContent = text; };
  const usable = typeof CompressionStream === 'function' && typeof Path2D === 'function';
  const paper = document.createElement('canvas');
  paper.width = paper.height = M.CANVAS;
  const ink = paper.getContext('2d', { willReadFrequently: true });

  let source = null;       // the address of a tile, once known
  let centre = { x: M.lonToX(-95), y: M.latToY(39) }, zoom = 4;
  let making = null;       // { stop } while a file is made
  let link = '';
  const drawn = new Map(); // pictures for the preview, by "style/z/x/y"

  // ---- getting tiles ---------------------------------------------------------------
  const wait = ms => new Promise(done => setTimeout(done, ms));
  async function ask(url, signal) {
    for (let attempt = 0; ; ++attempt) {
      let answer = null;
      try {
        answer = await fetch(url, { signal, credentials: 'omit' });
        if (answer.ok) return answer;
        if (answer.status === 404) return null;  // nothing there
      } catch (e) {
        if (signal && signal.aborted) throw e;
      }
      // Some ad blockers take the map service for a tracker: then there is no answer at all.
      if (attempt === 3) throw new Error(answer ? 'The map service did not answer. Try again in a few minutes.'
        : 'The map service could not be reached. If you use an ad blocker, allow tiles.openfreemap.org on this page.');
      const asked = answer && Number(answer.headers.get('Retry-After'));
      await wait(asked > 0 && asked <= 30 ? asked * 1000 : 1000 * 2 ** attempt);
    }
  }
  async function begin() {
    const about = await (await ask(HOST + 'planet')).json();
    const address = about && about.tiles && about.tiles[0];
    if (typeof address !== 'string' || !address.startsWith(HOST)) throw new Error('The map service answered in a new way. Please report this.');
    return address;
  }
  async function data(job, signal) {
    const url = source.replace('{z}', job.z).replace('{x}', job.x).replace('{y}', job.y);
    const answer = await ask(url, signal);
    return answer ? new Uint8Array(await answer.arrayBuffer()) : new Uint8Array(0);
  }

  // ---- the preview -------------------------------------------------------------------
  const size = () => Number(find('map-size').value), style = () => find('map-style').value;
  const finest = km => km <= 25 ? 16 : 15;
  const place = () => ({ lat: M.yToLat(centre.y), lon: M.xToLon(centre.x) });
  const planned = () => { const p = place(); return M.plan(p.lat, p.lon, size(), 7, finest(size())); };
  function look() {
    const ctx = view.getContext('2d'), z = zoom - 1, side = 2 ** z * M.CANVAS;
    const left = Math.round(centre.x * side - view.width / 2), top = Math.round(centre.y * side - view.height / 2);
    ctx.fillStyle = M.STYLES[style()].land;
    ctx.fillRect(0, 0, view.width, view.height);
    if (source) for (let ty = Math.floor(top / M.CANVAS); ty * M.CANVAS < top + view.height; ++ty) for (let tx = Math.floor(left / M.CANVAS); tx * M.CANVAS < left + view.width; ++tx) {
      const n = 2 ** z;
      if (ty < 0 || ty >= n) continue;
      const picture = tile({ z, x: ((tx % n) + n) % n, y: ty });
      if (picture) ctx.drawImage(picture, tx * M.CANVAS - left, ty * M.CANVAS - top);
    }
    // The chosen square, as wide as it is on the ground there.
    const metres = 40075016.7 * Math.cos(place().lat * Math.PI / 180) / side;
    const half = size() * 500 / metres;
    ctx.lineWidth = 3;
    ctx.strokeStyle = '#ffc34a';
    ctx.strokeRect(view.width / 2 - half, view.height / 2 - half, 2 * half, 2 * half);
    const p = place();
    say('map-where', `${p.lat.toFixed(4)}, ${p.lon.toFixed(4)}`);
    estimate();
  }
  function tile(job) {
    const name = `${style()}/${job.z}/${job.x}/${job.y}`, known = drawn.get(name);
    if (known !== undefined) return known;
    drawn.set(name, null);
    const look_ = style();
    data(job).then(bytes => {
      const c = document.createElement('canvas');
      c.width = c.height = M.CANVAS;
      M.drawTile(c.getContext('2d'), M.readTile(bytes), job.z, look_);
      drawn.set(name, c);
      if (drawn.size > 120) drawn.delete(drawn.keys().next().value);
      look();
    }).catch(e => { drawn.delete(name); say('map-status', e.message); });
    return null;
  }
  function estimate() {
    if (making) return;
    const p = planned(), many = p.jobs.length > LIMITS.tiles;
    find('map-make').disabled = !source || many || !usable;
    say('map-plan', many
      ? 'This far north or south that square is more than the map service gives in one download. Choose a smaller one.'
      : `${p.jobs.length.toLocaleString('en-US')} pieces to download. The file will have about ${Math.max(1, Math.round(p.tiles * 0.004))} MB.`);
  }
  function move(dx, dy) {
    const side = 2 ** (zoom - 1) * M.CANVAS;
    centre = { x: ((centre.x + dx / side) % 1 + 1) % 1, y: Math.max(0.02, Math.min(0.98, centre.y + dy / side)) };
    look();
  }
  function nearer(by) { zoom = Math.max(2, Math.min(15, zoom + by)); look(); }
  // Near enough that the chosen square fills most of the picture.
  function fit() {
    const wide = 40075016.7 * Math.cos(place().lat * Math.PI / 180), px = 0.85 * view.height;
    zoom = Math.max(2, Math.min(15, 1 + Math.floor(Math.log2(wide / (size() * 1000) * px / M.CANVAS))));
    look();
  }
  function go(lat, lon) {
    centre = { x: M.lonToX(lon), y: M.latToY(lat) };
    say('map-status', '');
    fit();
  }

  // ---- making the file ------------------------------------------------------------------
  // Cuts what is on the paper into four tiles of the device.
  function cut(nearest) {
    const tiles = [];
    for (const [dx, dy] of [[0, 0], [1, 0], [0, 1], [1, 1]]) {
      const px = ink.getImageData(dx * M.TILE, dy * M.TILE, M.TILE, M.TILE).data;
      const out = new Uint8Array(M.TILE * M.TILE);
      for (let i = 0, at = 0; i < out.length; ++i, at += 4) out[i] = nearest(px[at], px[at + 1], px[at + 2]);
      tiles.push([dx, dy, out]);
    }
    return tiles;
  }
  async function make() {
    const p = planned(), look_ = style(), colours = M.palette(look_), nearest = M.indexer(colours);
    const archive = new M.Archive(p.bounds, {
      name: 'Meshable map', type: 'baselayer', format: 'png',
      attribution: 'OpenFreeMap © OpenMapTiles Data from OpenStreetMap',
    });
    const abort = new AbortController(), started = Date.now();
    making = { stop: () => abort.abort() };
    let next = 0, done = 0, bytes = 0;
    const worker = async () => {
      while (next < p.jobs.length) {
        const job = p.jobs[next++], raw = await data(job, abort.signal);
        bytes += raw.length;
        if (bytes > LIMITS.bytes) throw new Error('That square holds more than the map service gives in one download. Choose a smaller one.');
        const layers = M.readTile(raw), cuts = [];
        M.drawTile(ink, layers, job.z, look_);
        for (const [dx, dy, px] of cut(nearest)) cuts.push([job.z + 1, job.x * 2 + dx, job.y * 2 + dy, px]);
        if (p.finer && job.z === M.DEEPEST) for (const [qx, qy] of [[0, 0], [1, 0], [0, 1], [1, 1]]) {
          M.drawTile(ink, layers, job.z, look_, 2, qx, qy);
          for (const [dx, dy, px] of cut(nearest)) cuts.push([job.z + 2, job.x * 4 + qx * 2 + dx, job.y * 4 + qy * 2 + dy, px]);
        }
        for (const [z, x, y, px] of cuts) archive.add(z, x, y, await M.png(px, colours));
        ++done;
        find('map-progress').value = done / p.jobs.length;
        const left = Math.ceil((Date.now() - started) / done * (p.jobs.length - done) / 1000);
        say('map-status', `${done.toLocaleString('en-US')} of ${p.jobs.length.toLocaleString('en-US')} pieces done, ${left > 90 ? Math.round(left / 60) + ' minutes' : left + ' seconds'} left. Keep this page open.`);
      }
    };
    try {
      await Promise.all(Array.from({ length: LIMITS.together }, worker));
    } finally {
      abort.abort();  // when one fails the others end, too
    }
    return { blob: new Blob(await archive.finish(), { type: 'application/octet-stream' }), tiles: archive.tiles.size };
  }
  async function start() {
    if (making) return;
    const p = place(), km = size();
    find('map-result').hidden = true;
    find('map-working').hidden = false;
    find('map-make').disabled = true;
    say('map-status', 'Starting...');
    try {
      const made = await make();
      if (link) URL.revokeObjectURL(link);
      link = URL.createObjectURL(made.blob);
      const file = `map_${p.lat.toFixed(2)}_${p.lon.toFixed(2)}_${km}km.pmtiles`;
      const a = find('map-save');
      a.href = link;
      a.download = file;
      a.textContent = `Save ${file} (${(made.blob.size / 1e6).toFixed(1)} MB)`;
      find('map-result').hidden = false;
      // Straight onto the card if one is chosen on this page (card-maps.js).
      const event = new CustomEvent('meshable-map', { cancelable: true, detail: { name: file, blob: made.blob } });
      say('map-status', document.dispatchEvent(event) ? 'Your map is ready. Save it, then put it on the card as shown below.'
        : 'Your map is ready and goes onto the card now. See below.');
    } catch (e) {
      say('map-status', e && e.name === 'AbortError' ? 'Stopped. Nothing was saved.' : e.message);
    } finally {
      making = null;
      find('map-working').hidden = true;
      estimate();
    }
  }

  // ---- the page ----------------------------------------------------------------------------
  async function open() {
    find('map-open').disabled = true;
    say('map-status', 'Asking for the map...');
    try {
      source = await begin();
      find('map-tools').hidden = false;
      find('map-first').hidden = true;
      say('map-status', usable ? 'Move the map until your area is in the yellow square.' : 'This browser can show the map but not make the file. Use a current Chrome, Edge, Firefox or Safari.');
      look();
    } catch (e) {
      say('map-status', e.message);
      find('map-open').disabled = false;
    }
  }
  const typed = () => {
    const m = /^\s*(-?\d{1,2}(?:\.\d+)?)\s*[, ]\s*(-?\d{1,3}(?:\.\d+)?)\s*$/.exec(find('map-place').value);
    if (m && Math.abs(m[1]) <= 85 && Math.abs(m[2]) <= 180) return go(Number(m[1]), Number(m[2]));
    say('map-status', 'Type two numbers, like 41.88, -87.63');
  };
  find('map-open').addEventListener('click', open);
  find('map-in').addEventListener('click', () => nearer(1));
  find('map-out').addEventListener('click', () => nearer(-1));
  find('map-go').addEventListener('click', typed);
  find('map-place').addEventListener('keydown', e => { if (e.key === 'Enter') { e.preventDefault(); typed(); } });
  find('map-size').addEventListener('change', () => zoom > 7 ? fit() : look());
  find('map-style').addEventListener('change', look);
  find('map-make').addEventListener('click', start);
  find('map-stop').addEventListener('click', () => making && making.stop());
  find('map-here').addEventListener('click', () => {
    if (!navigator.geolocation) return say('map-status', 'This browser does not know where you are. Move the map instead.');
    say('map-status', 'Asking your browser where you are...');
    navigator.geolocation.getCurrentPosition(
      p => { go(p.coords.latitude, p.coords.longitude); say('map-status', 'This stays in your browser.'); },
      () => say('map-status', 'Your browser did not say where you are. Move the map instead.'),
      { maximumAge: 600000, timeout: 20000 });
  });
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
})();
