'use strict';
(() => {
  const picker = document.getElementById('guide-device');
  const panel = document.getElementById('guide-content');
  const initial = picker.value;
  const options = new Map(Array.from(picker.options, option => [option.value, option.dataset.url]));
  let revision = 0;

  async function select(key, push) {
    if (!options.has(key)) key = 'general';
    const url = options.get(key);
    if (!url) return;
    if (!panel) {
      // A different firmware target always gets a fresh build state and consent.
      picker.value = initial;
      if (key !== initial) location.assign(url);
      return;
    }
    const request = ++revision;
    picker.value = key;
    if (push) history.pushState(null, '', url);
    panel.setAttribute('aria-busy', 'true');
    panel.textContent = 'Loading instructions…';
    try {
      const response = await fetch(url);
      if (!response.ok) throw Error();
      const doc = new DOMParser().parseFromString(await response.text(), 'text/html');
      const guide = doc.querySelector('#guide-content [data-guide]');
      if (!guide || guide.dataset.guide !== key) throw Error();
      if (revision === request) panel.replaceChildren(guide);
    } catch {
      if (revision === request) location.replace(url);
    } finally {
      if (revision === request) panel.removeAttribute('aria-busy');
    }
  }

  function restore() {
    if (!panel) { picker.value = initial; return; }
    const key = location.hash.slice(1) || new URLSearchParams(location.search).get('device') || 'general';
    const current = panel.querySelector('[data-guide]')?.dataset.guide;
    if (current !== key && (current !== 'general' || options.has(key))) select(key, false);
    else picker.value = current;
  }
  picker.addEventListener('change', () => select(picker.value, true));
  window.addEventListener('popstate', restore);
  window.addEventListener('pageshow', restore);
  restore();
})();
