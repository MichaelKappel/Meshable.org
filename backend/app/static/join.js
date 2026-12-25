'use strict';
// Join links (https://meshable.org/join#...) and network tags.
// Everything after '#' stays in this browser: the server never receives it.
// The payload format matches firmware/core/include/meshable/contacts/join.hpp.
(function () {
  const REGIONS = [
    // code, protocol name, place, lower kHz, upper kHz, licensed, default preset, profile
    [1, 'US', 'USA, Canada, Mexico', 902000, 928000, false, 0, 'std'],
    [2, 'EU_433', 'Europe 433 MHz', 433000, 434000, false, 0, 'std'],
    [3, 'EU_868', 'Europe 868 MHz', 869400, 869650, false, 0, 'eu868'],
    [29, 'EU_866', 'Europe 866 MHz', 865600, 867600, false, 10, 'lite'],
    [32, 'EU_N_868', 'Europe 868 MHz narrow', 869400, 869650, false, 13, 'narrow'],
    [4, 'CN', 'China', 470000, 510000, false, 0, 'std'],
    [5, 'JP', 'Japan', 920500, 923500, false, 0, 'std'],
    [6, 'ANZ', 'Australia, New Zealand 915', 915000, 928000, false, 0, 'std'],
    [22, 'ANZ_433', 'Australia, New Zealand 433', 433050, 434790, false, 0, 'std'],
    [9, 'RU', 'Russia', 868700, 869200, false, 0, 'std'],
    [7, 'KR', 'South Korea', 920000, 923000, false, 0, 'std'],
    [8, 'TW', 'Taiwan', 920000, 925000, false, 0, 'std'],
    [10, 'IN', 'India', 865000, 867000, false, 0, 'std'],
    [11, 'NZ_865', 'New Zealand 865', 864000, 868000, false, 0, 'std'],
    [12, 'TH', 'Thailand', 920000, 925000, false, 0, 'std'],
    [14, 'UA_433', 'Ukraine 433', 433000, 434700, false, 0, 'std'],
    [16, 'MY_433', 'Malaysia 433', 433000, 435000, false, 0, 'std'],
    [17, 'MY_919', 'Malaysia 919', 919000, 924000, false, 0, 'std'],
    [18, 'SG_923', 'Singapore', 917000, 925000, false, 0, 'std'],
    [19, 'PH_433', 'Philippines 433', 433000, 434700, false, 0, 'std'],
    [20, 'PH_868', 'Philippines 868', 868000, 869400, false, 0, 'std'],
    [21, 'PH_915', 'Philippines 915', 915000, 918000, false, 0, 'std'],
    [23, 'KZ_433', 'Kazakhstan 433', 433075, 434775, false, 0, 'std'],
    [24, 'KZ_863', 'Kazakhstan 863', 863000, 868000, false, 0, 'std'],
    [25, 'NP_865', 'Nepal', 865000, 868000, false, 0, 'std'],
    [26, 'BR_902', 'Brazil', 902000, 907500, false, 0, 'std'],
    [13, 'LORA_24', 'Worldwide 2.4 GHz', 2400000, 2483500, false, 0, 'std'],
    [27, 'ITU1_2M', 'Ham 2 m, ITU region 1', 144000, 146000, true, 14, 'tiny'],
    [28, 'ITU2_2M', 'Ham 2 m, ITU region 2', 144000, 148000, true, 14, 'tiny'],
    [33, 'ITU3_2M', 'Ham 2 m, ITU region 3', 144000, 148000, true, 14, 'tiny'],
    [37, 'ITU2_125CM', 'Ham 1.25 m, ITU region 2', 220000, 225000, true, 13, 'narrow'],
    [34, 'ITU1_70CM', 'Ham 70 cm, ITU region 1', 430000, 440000, true, 13, 'narrow'],
    [35, 'ITU2_70CM', 'Ham 70 cm, ITU region 2', 420000, 450000, true, 13, 'narrow'],
    [36, 'ITU3_70CM', 'Ham 70 cm, ITU region 3', 430000, 450000, true, 13, 'narrow']
  ].map(r => ({code: r[0], name: r[1], place: r[2], lower: r[3], upper: r[4], licensed: r[5], preset: r[6], profile: r[7]}));
  const PRESETS = ['Long Fast', 'Long Slow', 'Very Long Slow', 'Medium Slow', 'Medium Fast', 'Short Slow', 'Short Fast',
    'Long Moderate', 'Short Turbo', 'Long Turbo', 'Lite Fast', 'Lite Slow', 'Narrow Fast', 'Narrow Slow', 'Tiny Fast',
    'Tiny Slow', 'Medium Turbo'];
  const CHANNEL_NAMES = ['LongFast', 'LongSlow', 'Invalid', 'MediumSlow', 'MediumFast', 'ShortSlow', 'ShortFast',
    'LongMod', 'ShortTurbo', 'LongTurbo', 'LiteFast', 'LiteSlow', 'NarrowFast', 'NarrowSlow', 'TinyFast', 'TinySlow',
    'MediumTurbo'];
  const PROFILES = {std: [0, 1, 3, 4, 5, 6, 7, 8, 9, 16], eu868: [0, 1, 3, 4, 5, 6, 7], lite: [10, 11],
    narrow: [12, 13], tiny: [14, 15]};
  const MODELS = ['Meshable device', 'T-LoRa Pager', 'T-Deck Plus'];
  const PREFIX = 'https://meshable.org/join#';
  const region = code => REGIONS.find(r => r.code === code) || null;
  const printable = s => /^[\x20-\x7e]*$/.test(s);

  function b64urlDecode(text) {
    const s = text.replace(/=+$/, '').replace(/-/g, '+').replace(/_/g, '/');
    if (!/^[A-Za-z0-9+/]*$/.test(s) || s.length % 4 === 1) return null;
    const alphabet = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
    const out = [];
    let acc = 0, bits = 0;
    for (const c of s) {
      acc = (acc << 6) | alphabet.indexOf(c);
      bits += 6;
      if (bits >= 8) { bits -= 8; out.push((acc >> bits) & 255); }
    }
    return Uint8Array.from(out);
  }
  function b64urlEncode(bytes) {
    const alphabet = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_';
    let out = '';
    for (let i = 0; i < bytes.length; i += 3) {
      const v = (bytes[i] << 16) | ((bytes[i + 1] || 0) << 8) | (bytes[i + 2] || 0);
      out += alphabet[(v >> 18) & 63] + alphabet[(v >> 12) & 63];
      if (i + 1 < bytes.length) out += alphabet[(v >> 6) & 63];
      if (i + 2 < bytes.length) out += alphabet[v & 63];
    }
    return out;
  }
  const u16 = (b, i) => b[i] | (b[i + 1] << 8);
  const u32 = (b, i) => (b[i] | (b[i + 1] << 8) | (b[i + 2] << 16) | (b[i + 3] << 24)) >>> 0;
  const ascii = (b, i, n) => String.fromCharCode(...b.slice(i, i + n));

  // Decodes a join payload. Returns null for anything malformed.
  function decode(bytes) {
    if (!bytes || bytes.length < 4 || bytes.length > 128) return null;
    // Version 2 is version 1 plus tag 7, tamper protection (firmware v0.1.247).
    if (bytes[0] !== 77 || bytes[1] !== 74 || (bytes[2] !== 1 && bytes[2] !== 2) || (bytes[3] & ~1)) return null;
    const j = {region: 0, preset: 0, slot: 0, channel: '', key: null, keyState: 'public', aead: bytes[2] === 2,
      contact: null, meshcore: null};
    const seen = new Set();
    let at = 4;
    while (at < bytes.length) {
      if (at + 2 > bytes.length) return null;
      const tag = bytes[at], len = bytes[at + 1];
      at += 2;
      if (at + len > bytes.length) return null;
      if (tag >= 1 && tag <= 7) { if (seen.has(tag)) return null; seen.add(tag); }
      const v = bytes.slice(at, at + len);
      if (tag === 1) {
        if (len !== 4) return null;
        j.region = v[0]; j.preset = v[1]; j.slot = u16(v, 2);
      } else if (tag === 2) {
        const name = ascii(v, 0, len);
        if (len > 11 || !printable(name)) return null;
        j.channel = name;
      } else if (tag === 3) {
        if (len !== 1 && len !== 16 && len !== 32) return null;
        j.key = Array.from(v);
        j.keyState = len === 1 ? 'public' : 'included';
      } else if (tag === 4) {
        const n = v[21];
        if (len < 23 || n < 1 || n > 20 || 22 + n !== len) return null;
        const name = ascii(v, 22, n);
        if (!printable(name) || v.slice(0, 16).every(x => x === 0)) return null;
        j.contact = {model: MODELS[v[16]] ? v[16] : 0, node: u32(v, 17), name, id: Array.from(v.slice(0, 16))};
      } else if (tag === 5) {
        if (len !== 10) return null;
        j.meshcore = {khz: u32(v, 0), bw: u32(v, 4), sf: v[8], cr: v[9]};
      } else if (tag === 6) {
        if (len !== 0) return null;
        j.keyState = 'withheld';
      } else if (tag === 7) {
        if (len !== 0) return null;
      }
      at += len;
    }
    if (seen.has(3) && seen.has(6)) return null;
    if (seen.has(7) !== j.aead || (j.aead && j.keyState !== 'included')) return null;
    if (((bytes[3] & 1) !== 0) !== !!j.contact) return null;
    if (!j.region && !j.contact) return null;
    if (j.region) {
      const r = region(j.region);
      if (!r || !PROFILES[r.profile].includes(j.preset)) return null;
    } else if (seen.has(2) || seen.has(3) || seen.has(6)) return null;
    return j;
  }

  // A network-only payload (the website does not know any device identity).
  function encodeNetwork(n) {
    const r = region(n.region);
    if (!r || !PROFILES[r.profile].includes(n.preset)) return null;
    const name = n.channel || '';
    if (name.length > 11 || !printable(name)) return null;
    const withKey = n.keyState !== 'withheld' && n.key && n.key.length > 1;
    if (n.aead && !withKey) return null;
    const out = [77, 74, n.aead ? 2 : 1, 0, 1, 4, n.region, n.preset, n.slot & 255, n.slot >> 8];
    if (name) out.push(2, name.length, ...Array.from(name, c => c.charCodeAt(0)));
    if (n.keyState === 'withheld') out.push(6, 0);
    else if (withKey) out.push(3, n.key.length, ...n.key, ...(n.aead ? [7, 0] : []));
    else out.push(3, 1, 1);
    return Uint8Array.from(out);
  }

  function parseUrl(text) {
    let s = String(text || '').trim();
    s = s.replace(/^https?:\/\//, '').replace(/^www\./, '');
    const m = /^meshable\.org\/join\/?#(.+)$/.exec(s);
    if (!m) return null;
    const bytes = b64urlDecode(m[1]);
    return bytes ? decode(bytes) : null;
  }
  const url = bytes => PREFIX + b64urlEncode(bytes);
  const nodeId = n => '!' + (n >>> 0).toString(16).padStart(8, '0');
  const mhz = khz => (khz / 1000).toFixed(3).replace(/\.?0+$/, '');
  const channelName = j => j.channel || CHANNEL_NAMES[j.preset] || 'LongFast';

  // Meshtastic app channel link: ChannelSet { settings[0] { psk, name, use_aead },
  // lora_config { use_preset, modem_preset, region, hop_limit, tx_enabled,
  // channel_num } } as base64url protobuf. Only when the key is known.
  function meshtasticUrl(j) {
    if (!j.region || j.keyState === 'withheld') return null;
    const bytes = [];
    const varint = v => { do { bytes.push((v & 127) | (v > 127 ? 128 : 0)); v = Math.floor(v / 128); } while (v); };
    const field = (n, wire) => varint(n * 8 + wire);
    const psk = j.key || [1];
    const settings = [];
    settings.push(0x12, psk.length, ...psk);
    if (j.channel) settings.push(0x1a, j.channel.length, ...Array.from(j.channel, c => c.charCodeAt(0)));
    if (j.aead) settings.push(0x40, 1);  // ChannelSettings.use_aead, field 8
    const lora = [];
    const loraVarint = (n, v) => { lora.push(n * 8); let x = v; do { lora.push((x & 127) | (x > 127 ? 128 : 0)); x = Math.floor(x / 128); } while (x); };
    loraVarint(1, 1);
    if (j.preset) loraVarint(2, j.preset);
    loraVarint(7, j.region);
    loraVarint(8, 3);
    loraVarint(9, 1);
    if (j.slot) loraVarint(11, j.slot);
    field(1, 2); varint(settings.length); bytes.push(...settings);
    field(2, 2); varint(lora.length); bytes.push(...lora);
    return 'https://meshtastic.org/e/#' + b64urlEncode(Uint8Array.from(bytes));
  }

  const api = {REGIONS, PRESETS, PROFILES, decode, encodeNetwork, parseUrl, url, meshtasticUrl, nodeId, b64urlDecode,
    b64urlEncode, channelName};
  if (typeof globalThis !== 'undefined') globalThis.MeshableJoin = api;
  if (typeof document === 'undefined') return;

  // ---- page --------------------------------------------------------------------
  const el = id => document.getElementById(id);
  const text = (node, value) => { if (node) node.textContent = value; };
  function item(list, label, value) {
    if (!list) return;
    const li = document.createElement('li');
    const strong = document.createElement('strong');
    strong.textContent = label + ': ';
    li.appendChild(strong);
    li.appendChild(document.createTextNode(value));
    list.appendChild(li);
  }

  function showOffer() {
    const offer = el('join-offer'), error = el('join-error');
    const hash = (typeof location !== 'undefined' && location.hash) || '';
    if (!offer || hash.length < 2) return;
    const j = parseUrl('https://meshable.org/join' + hash);
    if (!j) { if (error) error.hidden = false; return; }
    offer.hidden = false;
    const facts = el('join-facts');
    text(el('join-title'), j.contact ? j.contact.name + ' invited you' : 'You are invited to a network');
    if (j.region) {
      const r = region(j.region);
      item(facts, 'Network', channelName(j) + (j.keyState === 'public' ? ' (public channel)' : ' (private)'));
      item(facts, 'Radio', r.place + ' (' + r.name + '), ' + PRESETS[j.preset] + (j.slot ? ', slot ' + j.slot : ''));
      item(facts, 'Band', mhz(r.lower) + '–' + mhz(r.upper) + ' MHz' + (r.licensed ? ', amateur radio license required' : ''));
      const legal = el('join-legal');
      if (legal) legal.hidden = false;
    }
    if (j.aead) item(facts, 'Tamper protection', 'on. Needs Meshtastic 2.8.1 or newer, or Meshable v0.1.247 or newer');
    if (j.keyState === 'withheld') item(facts, 'Key', 'not included: ask the person who gave you this to pair in person');
    if (j.contact) {
      item(facts, 'Contact', j.contact.name + ' (' + MODELS[j.contact.model] + ')');
      if (j.contact.node) item(facts, 'Meshtastic ID', nodeId(j.contact.node));
    }
    const mt = meshtasticUrl(j), link = el('join-meshtastic');
    if (link && mt) { link.href = mt; link.hidden = false; }
    const tip = el('join-meshtastic-tip');
    if (tip && mt) tip.hidden = false;
  }

  function setupMaker() {
    const regionSel = el('make-region'), presetSel = el('make-preset'), privacy = el('make-private');
    const includeKey = el('make-include-key'), sealed = el('make-protected'), name = el('make-name'), out = el('make-link'), status = el('make-status');
    const build = el('make-build'), write = el('make-write'), copy = el('make-copy');
    if (!regionSel || !presetSel || !build) return;
    for (const r of REGIONS) {
      const o = document.createElement('option');
      o.value = String(r.code);
      o.textContent = r.place + ' (' + r.name + ')';
      regionSel.appendChild(o);
    }
    const fillPresets = () => {
      const r = region(Number(regionSel.value)) || REGIONS[0];
      presetSel.textContent = '';
      for (const p of PROFILES[r.profile]) {
        const o = document.createElement('option');
        o.value = String(p);
        o.textContent = PRESETS[p] + (p === r.preset ? ' (recommended)' : '');
        if (p === r.preset) o.selected = true;
        presetSel.appendChild(o);
      }
    };
    regionSel.value = '1';
    fillPresets();
    regionSel.addEventListener('change', fillPresets);
    let key = null, current = '';
    const invalidate = () => { current = ''; if (out) out.value = ''; if (write) write.disabled = true; if (copy) copy.disabled = true; };
    for (const n of [regionSel, presetSel, privacy, includeKey, sealed, name]) if (n) n.addEventListener('change', invalidate);
    // The key can only go on a private network's tag, and protection only along with the key.
    const allowed = () => {
      if (includeKey) includeKey.disabled = !(privacy && privacy.checked);
      if (sealed) sealed.disabled = !(privacy && privacy.checked && includeKey && includeKey.checked);
    };
    if (privacy) privacy.addEventListener('change', () => { key = null; allowed(); });
    if (includeKey) includeKey.addEventListener('change', allowed);
    allowed();
    build.addEventListener('click', () => {
      const priv = privacy && privacy.checked;
      if (priv && !key) {
        if (typeof crypto === 'undefined' || !crypto.getRandomValues) { text(status, 'This browser cannot make a secure key.'); return; }
        key = Array.from(crypto.getRandomValues(new Uint8Array(16)));
      }
      const channel = (name && name.value || '').trim();
      const bytes = encodeNetwork({region: Number(regionSel.value), preset: Number(presetSel.value), slot: 0, channel,
        key: priv ? key : null, keyState: priv ? (includeKey && includeKey.checked ? 'included' : 'withheld') : 'public',
        aead: Boolean(priv && includeKey && includeKey.checked && sealed && sealed.checked)});
      if (!bytes) { text(status, 'Use up to 11 plain letters, digits or spaces for the network name.'); return; }
      current = url(bytes);
      if (out) out.value = current;
      if (copy) copy.disabled = false;
      const nfc = typeof NDEFReader !== 'undefined';
      if (write) write.disabled = !nfc;
      text(status, nfc ? 'Link ready. Hold a blank NTAG tag to the back of your phone, then press Write.'
                       : 'Link ready. Writing tags needs Chrome on Android; you can copy the link instead.');
    });
    if (write) write.addEventListener('click', async () => {
      if (!current || typeof NDEFReader === 'undefined') return;
      try {
        text(status, 'Hold the tag to your phone…');
        await new NDEFReader().write({records: [{recordType: 'url', data: current}]});
        text(status, 'Tag written. Tap it with a phone or a Meshable Pager to join.');
      } catch (e) {
        text(status, 'Could not write the tag (' + (e && e.name || 'error') + '). Allow NFC and try again.');
      }
    });
    if (copy) copy.addEventListener('click', async () => {
      if (!current) return;
      try { await navigator.clipboard.writeText(current); text(status, 'Link copied.'); }
      catch (e) { text(status, 'Select the link and copy it.'); }
    });
  }

  showOffer();
  setupMaker();
})();
