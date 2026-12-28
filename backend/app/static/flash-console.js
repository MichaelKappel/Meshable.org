'use strict';
(() => {
  const id = name => document.getElementById(name);
  const log = id('flash-log'), monitor = id('monitor-usb'), picker = id('guide-device');
  const meter = id('flash-progress'), stages = Array.from(id('flash-stages').children);
  const follow = id('flash-follow'), note = id('log-note');
  const expand = id('flash-expand'), clock = id('flash-time');
  const flashLabels = ['Check','USB','Erase','Write','Verify','Boot'];
  const buildLabels = ['Prepare','Pass 1','Pass 2','Compare','Inspect','Package'];
  const buildSteps = new Map([
    ['started',0],['source-inventory',0],['sdk-pin',0],['preflight',0],
    ['first',1],['second',2],['repeat-comparison',3],['offline-inspection',4],
    ['public-summary',5],['private-candidate',5],['final-consistency',5]
  ]);
  let latestBuild;
  let timer, started, reader, busy = false, stopping = false, lastBuild, stopWatch;
  function line(tag, value, style = '') {
    const row = document.createElement('div'), time = document.createElement('time'), label = document.createElement('b');
    time.textContent = new Date().toLocaleTimeString([], {hour12:false}) + ' ';
    label.textContent = tag.padEnd(7);
    row.className = style;
    const clean = String(value).slice(0,1024).replace(/\x1b\[[0-9;]*m/g,'')
      .replace(/(?:[\da-f]{2}:){5}[\da-f]{2}/ig,'[MAC]')
      .replace(/\b(password|token|secret|psk|private[ _-]?key)\b\s*[:=].*/ig,'$1=[hidden]');
    const message = document.createElement('span');
    message.textContent = clean;
    row.append(time,label,message);
    log.append(row);
    while (log.childElementCount > 600) log.firstElementChild.remove();
    if (follow.checked) log.scrollTop = log.scrollHeight;
  }
  function track(labels,index) {
    id('flash-stages').hidden = index < 0;
    stages.forEach((el,i) => {
      el.textContent = labels[i];
      el.className = index > i ? 'done' : index === i ? 'current' : '';
      if (index===i) el.setAttribute('aria-current','step');
      else el.removeAttribute('aria-current');
    });
  }
  function stage(index, message, percent) {
    track(flashLabels,index);
    id('flash-phase').textContent = message;
    meter.hidden = index<0 || index===6 || (percent===0 && index!==3 && index!==4);
    id('flash-percent').textContent = meter.hidden || percent==null ? '' : percent+'%';
    if (percent == null) meter.removeAttribute('value'); else meter.value = percent;
  }
  function renderBuild({state,step,message}) {
    const done = state==='available';
    const position = buildSteps.get(step);
    const index = done ? buildLabels.length : state==='in_progress' ? (position ?? -1) : -1;
    track(buildLabels,index);
    clock.hidden=true;
    meter.hidden=true;
    id('flash-percent').textContent='';
    id('flash-phase').textContent=message;
  }
  function build(message,state,step) {
    latestBuild={message,state,step};
    if (!busy) renderBuild(latestBuild);
    if(message!==lastBuild) {
      const style=state==='available'?'ok':state==='attention'||state==='offline'?'warn':'';
      line('BUILD',message,style);
      lastBuild=message;
    }
  }
  function lock() {
    if (busy) return false;
    busy = picker.disabled = monitor.disabled = true;
    clock.hidden=false;
    started = performance.now();
    const tick = () => {
      const s = Math.floor((performance.now()-started)/1000);
      id('flash-time').textContent = [Math.floor(s/60),s%60].map(n=>String(n).padStart(2,'0')).join(':');
    };
    tick(); timer = setInterval(tick,1000);
    id('flash-log').closest('section').scrollIntoView({block:'nearest'});
    return true;
  }
  function unlock() {
    clearInterval(timer);
    monitor.textContent = 'Monitor USB';
    busy = picker.disabled = monitor.disabled = false;
    if(latestBuild)renderBuild(latestBuild);
  }
  // What the device showed since "Monitor USB" or the last install (v0.1.245).
  let installed='';  // the version this page has just written, while it follows the start
  let watch={ready:false,unasked:0,advised:false,undone:false};
  function advise() {
    if (watch.advised) return;
    watch.advised=true;
    line('HELP','The device restarted by itself. The usual cause is power: charge the battery for a while and plug the cable straight into the computer, not a hub. If it goes on, copy this log and report it.','warn');
  }
  function deviceLine(text) {
    // The firmware says why it started; only some reasons need attention.
    const reason = text.match(/Start reason: (.+)/)?.[1];
    const unasked = /brownout|program fault|watchdog/i.test(reason || '');
    const failure = !reason && !/\bmeshable: Check: /.test(text) && /Pager stopped|startup failed|terminal fault|display or startup fault|brownout|panic|Guru Meditation/i.test(text);
    const ready = /Meshable display ready:/.test(text);
    const set = /\bClock: .*, from your computer/.test(text);
    // A part that fails is no failure of the installation: the card says it.
    window.deviceHealth?.take(text);
    const poor = /\bmeshable: Check: \w+ (fails|look)\b/.test(text);
    // Whether the new version is kept or the device went back (v0.1.257).
    const program = text.match(/\bmeshable: Program: (.+)/)?.[1] || '';
    const kept = /runs well and is kept/.test(program);
    // A version from before that one says only which it is, in its report.
    const runs = text.match(/\bmeshable: Check: Meshable (\d+\.\d+\.\d+) on /)?.[1];
    const undone = !watch.undone && (/did not (run well|start)/.test(program) || !!(installed && runs && runs !== installed));
    line('DEVICE',text,failure?'error':ready||set||kept?'ok':undone||unasked||poor||/warn/i.test(text)?'warn':'');
    if (unasked) { watch.unasked++; advise(); }
    if (undone) {
      watch.undone=watch.advised=true;
      line('HELP','The new version did not run well on this device, so it went back to the one before. Contacts and settings are still there. Please copy this log and report it.','warn');
    }
    if (failure) stage(-1,'Device reported a fault · see log',0);
    else if (undone && watch.ready) stage(-1,'Back on the old version · see log',0);
    else if (kept) stage(stopWatch ? 6 : -1,'The device keeps the new version',100);
    else if (ready) {
      watch.ready=true;
      stage(stopWatch ? 6 : -1,watch.undone?'Back on the old version · see log':watch.unasked?'Running again after a restart · see log':'Meshable reported display ready',100);
    }
    else if (/waiting for download/i.test(text)) stage(-1,'Download mode · release BOOT and tap RST',0);
  }
  // After a reset the ESP32-S3's own USB port disappears and returns as a new
  // port; USB-UART bridges keep the same one. Previously authorized ports are
  // listed by getPorts() without a new permission prompt.
  async function waitForPort(old, ms) {
    if (!navigator.serial?.getPorts) return null;
    const info = old?.getInfo?.() || {};
    const same = p => { const i = p.getInfo?.() || {}; return i.usbVendorId === info.usbVendorId && i.usbProductId === info.usbProductId; };
    const begin = Date.now();
    while (Date.now() - begin < ms && !stopping) {
      const ports = (await navigator.serial.getPorts()).filter(same);
      const fresh = ports.find(p => p !== old);
      if (fresh) return fresh;
      if (ports.includes(old) && Date.now() - begin > 2000) return old;
      await new Promise(r => setTimeout(r, 400));
    }
    return null;
  }
  // Reads one connection to its end; true when the device went away.
  async function read(port, afterWrite, again) {
    let opened=false, pending='', received=false, lost=false, telling;
    // The device has no way to know the time by itself, this computer has. It is
    // told once per connection: when it asks at its start, or when it is quiet
    // because it started long ago. Other firmware does not know the line.
    const tellTime = () => {
      telling ??= window.deviceTime?.send(port).then(sent => {
        if (sent) line('TIME','Sent the time and time zone of this computer to the device, over USB only.');
      });
    };
    let quiet;
    const decoder = new TextDecoder();
    const onDisconnect = e => { if (e.target === port) { lost = true; reader?.cancel().catch(()=>{}); } };
    navigator.serial?.addEventListener?.('disconnect', onDisconnect);
    try {
      await port.open({baudRate:115200,bufferSize:65536});
      opened=true;
      reader = port.readable.getReader();
      monitor.disabled=false;
      monitor.textContent='Stop monitor';
      if (port.getInfo?.().usbVendorId === 0x303a) quiet = setTimeout(() => { if (!received) tellTime(); }, 3000);
      if (!again) {
        stage(afterWrite?5:-1,afterWrite?'Installed · listening for the boot log':'USB monitor · listening',0);
        line('USB',afterWrite?'Listening for the boot log at 115200 baud.':'Listening at 115200 baud. If quiet, release the keys and tap RST once.');
      }
      while (!stopping) {
        let chunk;
        try { chunk = await reader.read(); } catch { lost = true; break; }
        const {value,done} = chunk;
        if (done) break;
        if (!received) { received=true; line('USB','Serial output detected.'); }
        const lines = (pending+decoder.decode(value,{stream:true})).split(/[\r\n]+/);
        pending = lines.pop().slice(-1024);
        for (const entry of lines) if (entry) deviceLine(entry);
        if (lines.some(entry => window.deviceTime?.wants(entry))) tellTime();
      }
      if (pending) deviceLine(pending);
    } catch (e) {
      if (!afterWrite && !again) throw e;
      lost = true;
    } finally {
      clearTimeout(quiet);
      await telling;
      navigator.serial?.removeEventListener?.('disconnect', onDisconnect);
      reader?.releaseLock(); reader=null;
      if (opened) await port.close().catch(()=>{});
    }
    return lost && !stopping;
  }
  // Follows the device over restarts: each one takes its USB port away for a
  // moment, and the line that says why comes after it returns.
  const reconnectLimit = 6;
  async function listen(port, afterWrite=false) {
    stopping = false; stopWatch = afterWrite;
    watch={ready:false,unasked:0,advised:false,undone:false};
    window.deviceHealth?.reset();
    let closing = 'Port closed. Choose Monitor USB to reconnect.', drops = 0;
    if (afterWrite) closing = 'Boot log closed.';
    for (let again = 0; await read(port, afterWrite, again); again++) {
      if (watch.ready) {
        // Once is what RST or a pulled cable looks like.
        if (++drops > 1) advise();
        watch.ready=false;
        stage(-1,'Device disconnected after it had started',0);
        line('USB','USB disconnected after Meshable had started: it restarted, lost power or was unplugged. Reconnecting to read why…','warn');
      } else if (afterWrite && !again) line('USB','USB disconnected while the device restarted. This is normal. Reconnecting…');
      else line('USB','USB disconnected. Reconnecting…',again?'warn':'');
      if (again === reconnectLimit) {
        advise();
        closing = `Stopped after ${reconnectLimit + 1} disconnections in a row.`;
        stage(-1,'Device keeps disconnecting · see log',0);
        break;
      }
      const next = await waitForPort(port, 15000);
      if (!next) {
        closing = stopping ? '' : 'USB did not reconnect by itself. Look at the device screen, or choose Monitor USB.';
        break;
      }
      line('USB','USB reconnected.');
      port = next;
    }
    line('USB',stopping?'Monitor stopped.':closing,stopping?'':'warn');
    if (id('flash-phase').textContent.includes('listening'))
      stage(-1,afterWrite?'Installed and verified · check the device screen':'Monitor closed',0);
  }
  // Called once all images are verified: reset, then follow the device.
  async function restartAndWatch(port, reset, version='') {
    stage(5,'Installed · restarting the device',0);
    line('RESET','Restarting the device. USB disconnects briefly; that is normal.');
    await reset();
    const next = await waitForPort(port, 8000) || port;
    installed = version;
    try { await listen(next, true); } finally { installed = ''; }
  }
  monitor.onclick = async () => {
    if (reader || (busy && !monitor.disabled)) {  // reading, or waiting for the port to return
      stopping=true; monitor.disabled=true; await reader?.cancel().catch(()=>{}); return;
    }
    if (!navigator.serial || !window.isSecureContext) return line('USB','Use desktop Chrome or Edge over HTTPS.','warn');
    if (!lock()) return;
    stage(-1,'Choose a USB port to monitor',0);
    try { await listen(await navigator.serial.requestPort()); }
    catch (e) {
      const msg=e.name==='NotFoundError'?'USB selection cancelled.':'Cannot read port. Close other serial tools and reconnect.';
      stage(-1,msg,0);line('USB',msg,'warn');
    }
    finally { unlock(); }
  };
  expand.onclick=()=>{
    const open=log.className!=='expanded';
    log.className=open?'expanded':'';
    expand.textContent=open?'Collapse log':'Expand log';
    expand.setAttribute('aria-pressed',String(open));
    if(open)log.closest('section').scrollIntoView({block:'start'});
    if(follow.checked)log.scrollTop=log.scrollHeight;
  };
  id('flash-clear').onclick=()=>{
    log.replaceChildren();
    note.textContent='Log cleared. The current operation continues.';
  };
  id('flash-copy').onclick=async()=>{
    try { await navigator.clipboard.writeText(log.innerText); note.textContent='Copied. Check for personal information before sharing.'; }
    catch { note.textContent='Clipboard unavailable. Select the log text to copy it.'; }
  };
  follow.onchange=()=>{if(follow.checked)log.scrollTop=log.scrollHeight;};
  window.flashConsole = {line,stage,lock,unlock,listen,restartAndWatch,build,get busy(){return busy;}};
  if(document.getElementById('build-panel')?.dataset.state)
    renderBuild({state:'checking',message:'Checking firmware availability…'});
  line('TARGET',picker.selectedOptions[0].textContent);
  if (!window.isSecureContext || !navigator.serial?.requestPort) {
    monitor.disabled=true;
    note.textContent='For USB access, open this page in desktop Chrome or Edge over HTTPS.';
  }
})();
