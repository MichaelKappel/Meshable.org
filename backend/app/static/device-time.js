'use strict';
// Tells a Meshable device the time of this computer (v0.1.253), over the USB
// cable and never to this website. The device takes one line for it
// (firmware/core/include/meshable/clock/usb_line.hpp):
//   MESHABLE-TIME 1 <Unix seconds> <minutes east of UTC in winter> <summer time rule> <12|24>
(() => {
  const hour = 36e5, day = 24 * hour;
  // The nth Sunday of a month (from 0), or with n = 0 the last one; midnight UTC.
  const sunday = (year, month, n) => {
    const from = new Date(Date.UTC(year, n ? month : month + 1, n ? 7 * n - 6 : 0));
    return from.getTime() + (n ? (7 - from.getUTCDay()) % 7 : -from.getUTCDay()) * day;
  };
  // The device's rules (clock/zones.hpp): when summer time begins in a year and
  // when it ends, for a place that is `east` of UTC in winter.
  const rules = [
    [1, (y, east) => [sunday(y, 2, 2) + 2 * hour - east, sunday(y, 10, 1) + hour - east]],
    [2, y => [sunday(y, 2, 0) + hour, sunday(y, 9, 0) + hour]],
    [3, (y, east) => [sunday(y, 9, 1) + 2 * hour - east, sunday(y + 1, 3, 1) + 2 * hour - east]],
    [4, (y, east) => [sunday(y, 8, 0) + 2 * hour - east, sunday(y + 1, 3, 1) + 2 * hour - east]],
  ];
  const offset = t => -new Date(t).getTimezoneOffset() * 6e4;
  // Which rule this computer's zone follows over the next year. A zone with
  // rules of its own is right until its next change, then an hour off.
  function zone(now = Date.now()) {
    const times = Array.from({length: 366 * 4}, (_, i) => now + i * 6 * hour);
    const winter = Math.min(...times.map(offset));
    if (times.every(t => offset(t) === winter)) return {minutes: winter / 6e4, summer: 0};
    const year = new Date(now).getUTCFullYear();
    for (const [summer, rule] of rules) {
      const spans = [year - 1, year, year + 1].map(y => rule(y, winter));
      const right = t => offset(t) === winter + (spans.some(([from, to]) => t >= from && t < to) ? hour : 0);
      if (times.every(right) && spans.flat().filter(t => t > now && t < now + 365 * day)
        .every(t => right(t - 6e4) && right(t))) return {minutes: winter / 6e4, summer};
    }
    return {minutes: offset(now) / 6e4, summer: 0};
  }
  const hours = () => new Intl.DateTimeFormat([], {hour: 'numeric'}).resolvedOptions().hour12 ? 12 : 24;
  const line = (now = Date.now()) => {
    const {minutes, summer} = zone(now);
    return `MESHABLE-TIME 1 ${Math.round(now / 1000)} ${minutes} ${summer} ${hours()}\n`;
  };
  // Firmware from v0.1.253 on says this once at every start, and then listens.
  const wants = text => /\bmeshable: Clock(?: chip| kept)?: /.test(text);
  // With it goes the wish for the device's report (device-health.js). Both lines
  // fit the port's buffer; if they do not go out all the same, the port is not
  // kept from closing.
  async function send(port, patience = 2000) {
    const writer = port.writable?.getWriter();
    if (!writer) return false;
    const late = new Promise(done => setTimeout(() => done(false), patience));
    const sent = writer.write(new TextEncoder().encode('\n' + line() + (window.deviceHealth?.request ?? ''))).then(() => true, () => false);
    const result = await Promise.race([sent, late]);
    writer.releaseLock();
    return result;
  }
  window.deviceTime = {zone, line, wants, send};
})();
