// Maps from this website or from one memory card onto another (v0.1.258), on
// the page about maps. The browser asks for the card's folder and writes only
// into MESHABLE/MAPS there: never over a file, never anywhere else, and nothing
// of the card leaves this computer. Browsers without that ability save files
// as always.
(() => {
  'use strict';
  const END = '.pmtiles', KEEP = 1.5e9;
  const megabytes = n => n < 1048576 ? Math.max(1, Math.round(n / 1024)) + ' kB' : (n / 1048576).toFixed(n < 10485760 ? 1 : 0) + ' MB';
  // As the device names them (shelf.hpp): nothing that leads out of the folder.
  function plain(name) {
    let t = String(name).replace(/\.pmtiles$/i, '').replace(/[^A-Za-z0-9 ._()+,-]/g, '_').replace(/^[ .]+/, '').slice(0, 40).replace(/[ .]+$/, '');
    return t || 'Map';
  }
  async function has(folder, name, kind) {
    try { return await (kind === 'directory' ? folder.getDirectoryHandle(name) : folder.getFileHandle(name)); }
    catch (e) { if (e.name === 'NotFoundError' || e.name === 'TypeMismatchError') return null; throw e; }
  }
  // Whatever the visitor pointed at: the card, its MESHABLE, or the maps folder.
  async function mapsFolder(chosen, make) {
    const name = chosen.name.toUpperCase();
    if (name === 'MAPS') return chosen;
    const own = name === 'MESHABLE' ? chosen
      : await has(chosen, 'MESHABLE', 'directory') || (make ? await chosen.getDirectoryHandle('MESHABLE', { create: true }) : null);
    return own && (await has(own, 'MAPS', 'directory') || (make ? await own.getDirectoryHandle('MAPS', { create: true }) : null));
  }
  async function list(folder) {
    const out = [];
    if (folder) for await (const [name, entry] of folder.entries())
      if (entry.kind === 'file' && !name.startsWith('.') && name.toLowerCase().endsWith(END)) {
        const file = await entry.getFile();
        out.push({ name: plain(name), size: file.size, file });
      }
    return out.sort((a, b) => a.name.localeCompare(b.name));
  }
  // `body`: a stream or a Blob. The browser keeps what it writes aside until it
  // is whole, so a card pulled out too early has the map or has it not.
  async function put(folder, name, size, body, tell) {
    const there = new Map((await list(folder)).map(m => [m.name.toLowerCase(), m]));
    const wanted = plain(name);
    if (there.has(wanted.toLowerCase()) && there.get(wanted.toLowerCase()).size === size) return { name: wanted, there: true };
    let free = wanted;
    for (let i = 2; there.has(free.toLowerCase()); ++i) free = plain(wanted.slice(0, 36) + ' ' + i);
    const file = await folder.getFileHandle(free + END, { create: true });
    let out = null, at = 0;
    try {
      out = await file.createWritable();
      const reader = (body.stream ? body.stream() : body).getReader();
      for (;;) {
        const { done, value } = await reader.read();
        if (done) break;
        await out.write(value);
        at += value.length;
        if (tell) tell(at, size);
      }
      if (at !== size) throw new Error('It did not arrive whole. Try again.');
      await out.close();
    } catch (e) {
      try { if (out) await out.abort(); } catch { /* the first reason counts */ }
      try { await folder.removeEntry(free + END); } catch { /* the card is out */ }
      throw e;
    }
    return { name: free, there: false };
  }
  function words(e) {
    if (e.name === 'AbortError') return '';
    if (e.name === 'QuotaExceededError') return 'The card has no room for it.';
    if (e.name === 'NotAllowedError' || e.name === 'SecurityError') return 'The browser may not write there. Choose the card again and allow it.';
    if (e.name === 'NotFoundError' || e.name === 'NotReadableError' || e.name === 'InvalidStateError') return 'The card is not there any more. Put it in and choose it again.';
    return e.message || 'It did not work. Try again.';
  }
  globalThis.MeshableCard = { plain, mapsFolder, list, put, words, megabytes, KEEP };

  // ---- the page -------------------------------------------------------------------------
  const find = id => globalThis.document && document.getElementById(id);
  const pick = find('card-pick');
  if (!pick) return;
  const say = text => { find('card-status').textContent = text; };
  const able = typeof globalThis.showDirectoryPicker === 'function';
  let folder = null, held = null, busy = false;
  if (!able) { find('card-tools').hidden = true; find('card-unable').hidden = false; }

  const bar = (at, of) => { const p = find('card-progress'); p.hidden = at >= of; p.value = of ? at / of : 0; };
  async function show() {
    const maps = await list(folder), box = find('card-list');
    box.replaceChildren(...maps.map(m => {
      const row = document.createElement('li'), label = document.createElement('label'), tick = document.createElement('input');
      tick.type = 'checkbox'; tick.checked = true; tick.value = m.name;
      label.append(tick, ` ${m.name}, ${megabytes(m.size)}`);
      row.append(label);
      return row;
    }));
    find('card-copy').hidden = !maps.length || !!held;
    return maps;
  }
  async function work(what) {
    if (busy) return;
    busy = true;
    try { await what(); }
    catch (e) { say(words(e)); }
    finally { busy = false; bar(1, 1); }
  }
  async function choose() {
    const chosen = await showDirectoryPicker({ id: 'meshable-card', mode: 'readwrite' });
    folder = await mapsFolder(chosen, true);
    find('card-chosen').textContent = `The card is chosen: “${chosen.name}”.`;
    if (held) {
      // The other card: what was read from the first one goes there.
      let done = 0, there = 0, at = 0;
      const all = held.reduce((n, m) => n + m.size, 0);
      for (const m of held) {
        const r = await put(folder, m.name, m.size, m.body, now => bar(at + now, all));
        at += m.size;
        if (r.there) ++there; else ++done;
      }
      held = null;
      say(`${done} map${done === 1 ? '' : 's'} written${there ? `, ${there} there already` : ''}. Eject the card before you take it out. For one more card, tick and copy again.`);
    } else {
      const n = (await show()).length;
      say(n ? `${n} map${n === 1 ? '' : 's'} on it.` : 'No map on it yet. Now choose your continent, then the streets near you: both go straight onto the card.');
      return;
    }
    await show();
  }
  pick.addEventListener('click', () => work(choose));
  find('card-copy').addEventListener('click', () => work(async () => {
    const ticked = new Set([...find('card-list').querySelectorAll('input:checked')].map(i => i.value));
    const maps = (await list(folder)).filter(m => ticked.has(m.name));
    const size = maps.reduce((n, m) => n + m.size, 0);
    if (!maps.length) return say('Tick the maps to copy first.');
    if (size > KEEP) return say(`That is ${megabytes(size)}. Copy at most ${megabytes(KEEP)} at a time.`);
    say('Reading…');
    const got = [];
    let at = 0;
    for (const m of maps) {
      got.push({ name: m.name, size: m.size, body: new Blob([await m.file.arrayBuffer()]) });
      at += m.size;
      bar(at, size);
    }
    held = got;
    find('card-copy').hidden = true;
    say(`${megabytes(size)} read. Now eject this card, put the other one in, and choose it with the button.`);
  }));
  // A map from this website or from the map maker, straight onto the card.
  async function save(name, size, body) {
    const r = await put(folder, name, size, body, bar);
    say(r.there ? `${r.name} is on the card already.` : `${r.name} is on the card. Add another map, or eject the card.`);
    await show();
  }
  for (const link of document.querySelectorAll('[data-continent]'))
    link.addEventListener('click', e => {
      if (!folder || held) return;  // saved like any file
      e.preventDefault();
      work(async () => {
        say(`Getting ${link.dataset.continent}…`);
        const answer = await fetch(link.getAttribute('href'));
        if (!answer.ok || !answer.body) throw new Error('The website did not give it. Try again later.');
        await save(link.dataset.continent, Number(link.dataset.bytes), answer.body);
      });
    });
  document.addEventListener('meshable-map', e => {
    if (!folder || held) return;
    e.preventDefault();
    work(() => save(e.detail.name, e.detail.blob.size, e.detail.blob));
  });
})();
