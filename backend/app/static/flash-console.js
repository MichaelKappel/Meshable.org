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
  function deviceLine(text) {
    const failure = /Pager stopped|startup failed|terminal fault|display or startup fault|brownout|panic|Guru Meditation/i.test(text);
    const ready = /Meshable display ready:/.test(text);
    line('DEVICE',text,failure?'error':ready?'ok':/warn/i.test(text)?'warn':'');
    if (failure) stage(-1,'Device reported a fault · see log',0);
    else if (ready) stage(stopWatch ? 6 : -1,'Meshable reported display ready',100);
    else if (/waiting for download/i.test(text)) stage(-1,'Download mode · release BOOT and tap RST',0);
  }
  async function listen(port, afterWrite=false) {
    stopping = false; stopWatch = afterWrite;
    let opened=false, pending='', received=false;
    const decoder = new TextDecoder();
    try {
      await port.open({baudRate:115200,bufferSize:65536});
      opened=true;
      reader = port.readable.getReader();
      monitor.disabled=false;
      monitor.textContent='Stop monitor';
      stage(afterWrite?5:-1,afterWrite?'Write verified · listening for boot':'USB monitor · listening',0);
      line('USB','Listening at 115200 baud. If quiet, release the keys and tap RST once.');
      while (!stopping) {
        const {value,done} = await reader.read();
        if (done) break;
        if (!received) { received=true; line('USB','Serial output detected.'); }
        const lines = (pending+decoder.decode(value,{stream:true})).split(/[\r\n]+/);
        pending = lines.pop().slice(-1024);
        for (const entry of lines) if (entry) deviceLine(entry);
      }
      if (pending) deviceLine(pending);
    } finally {
      reader?.releaseLock(); reader=null;
      if (opened) await port.close().catch(()=>{});
      line('USB',stopping?'Monitor stopped.':'Port closed. Choose Monitor USB to reconnect.',stopping?'':'warn');
      if (id('flash-phase').textContent.includes('listening'))
        stage(-1,afterWrite?'Write verified · boot unconfirmed':'Monitor closed',0);
    }
  }
  monitor.onclick = async () => {
    if (reader) { stopping=true; monitor.disabled=true; await reader.cancel().catch(()=>{}); return; }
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
  window.flashConsole = {line,stage,lock,unlock,listen,build,get busy(){return busy;}};
  if(document.getElementById('build-panel')?.dataset.state)
    renderBuild({state:'checking',message:'Checking firmware availability…'});
  line('TARGET',picker.selectedOptions[0].textContent);
  if (!window.isSecureContext || !navigator.serial?.requestPort) {
    monitor.disabled=true;
    note.textContent='For USB access, open this page in desktop Chrome or Edge over HTTPS.';
  }
})();
