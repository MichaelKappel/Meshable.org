'use strict';
(() => {
  const id = name => document.getElementById(name);
  const checks = [...document.querySelectorAll('[data-install-check]')];
  const container = id('experimental-connect'), status = id('experimental-status'), retry = id('retry-installer');
  const {board, manifest:path, version} = container.dataset;
  const device = container.dataset.device || board;
  // Pre-filled public GitHub device report; the form ids are device, firmware and result.
  const REPORT = 'https://github.com/MichaelKappel/Meshable.org/issues/new';
  function reportLink(target, result) {
    const query = new URLSearchParams({template:'device-report.yml', title:'[Device report] '+target+' · v'+version+' · '+result,
      device:target, firmware:version, result});
    // What the device said about itself (device-health.js), to be read before it is sent.
    const found = window.deviceHealth?.report();
    if (found) query.set('details', found);
    return REPORT+'?'+query.toString();
  }
  function showOutcome(target) {
    const box = id('install-outcome');
    if (!box) return;
    const fill = () => [['report-started','Started and works'],['report-problems','Started with problems'],['report-failed','Did not start']]
      .forEach(([name,result]) => { const a = id(name); if (a) a.href = reportLink(target, result); });
    // The device is restarted after this: nothing here may stop that.
    try {
      fill();
      document.addEventListener('device-health', fill);  // the report comes a minute later
    } catch { /* the template's plain report link remains */ }
    box.hidden = false;
  }
  const prefix = '/api/v1/experimental/' + (board==='deck'?'deck/':'');
  const names = ['bootloader.bin','partition-table.bin','meshable_native_probe.bin'];
  const labels = ['Bootloader','Partition table','Meshable OS'];
  const ui = window.flashConsole, check = window.deviceCheck;
  const ready = () => checks.length===4 && checks.every(c=>c.checked);
  let generation=0, active, writing=false;
  function updateCount(){
    const count=checks.filter(c=>c.checked).length;
    id('check-count').textContent=count+' of '+checks.length;
    return count;
  }
  function valid(data) {
    if (!['pager','deck'].includes(board) || !/^0\.1\.\d{3}$/.test(version) ||
        !path.startsWith(prefix) || !/^[a-f0-9]{64}\/manifest\.json$/.test(path.slice(prefix.length)) ||
        data?.version!==version || data.builds?.length!==1) return false;
    const build=data.builds[0];
    let end=0;
    return build?.chipFamily==='ESP32-S3' && Array.isArray(build.parts) && build.parts.length===3 &&
      build.parts.every((p,i)=>{
        if (!p || p.path!==path.slice(0,-13)+names[i] ||
            !Number.isSafeInteger(p.offset) || p.offset<end || p.offset%4096 ||
            (i===0 && p.offset!==0) || (i===1 && p.bytes>4096) || (i===2 && p.offset%65536) ||
            !Number.isSafeInteger(p.bytes) || p.bytes<1 || p.offset+p.bytes>16777216 ||
            !/^[a-f0-9]{64}$/.test(p.sha256) || !/^[a-f0-9]{32}$/.test(p.md5)) return false;
        end=p.offset+p.bytes;
        return true;
      });
  }
  async function request(url,signal) {
    const response=await fetch(url,{cache:'no-store',redirect:'error',signal});
    if (!response.ok) throw Error('Firmware unavailable. Refresh this page.');
    return response;
  }
  // Starts the new firmware (v0.1.244). esptool-js 0.7.1's own hard reset only
  // releases the reset line without ever asserting it, so the device stayed in
  // the loader (espressif/esptool-js#279). As Espressif's esptool does it:
  // clear a forced download boot, then pulse reset over USB. That reset does
  // not read the BOOT button again, so when the device was put into download
  // mode by hand, the watchdog restarts the whole chip instead.
  const RTC=0x60008000, STRAP=0x60004038, WDT_KEY=0x50D83AA1;
  async function restart(loader, port) {
    const wait=ms=>new Promise(r=>setTimeout(r,ms));
    let fired=false;
    try {
      await loader.writeReg(RTC+0x12C,0,1);
      if(!(await loader.readReg(STRAP) & 8)) {
        await loader.writeReg(RTC+0xB0,WDT_KEY);
        await loader.writeReg(RTC+0x9C,2000);
        fired=true;  // from here on USB may vanish at any moment: that is the restart
        await loader.writeReg(RTC+0x98,0xD0000102);
        await loader.writeReg(RTC+0xB0,0);
        await wait(500);
        return;
      }
    } catch { if(fired)return; /* otherwise the reset line still works */ }
    await port.setSignals({dataTerminalReady:false,requestToSend:true});
    await wait(200);
    await port.setSignals({dataTerminalReady:false,requestToSend:false}).catch(()=>{});
  }
  // Shows what was found and waits for one of two buttons, whose words say what
  // happens to saved data (v0.1.249; before, a browser question).
  function review(found) {
    const card=id('device-review'), facts=id('review-facts'), go=id('review-go'), stop=id('review-cancel');
    facts.replaceChildren();
    for(const {name,value,style} of found.facts){
      const dt=document.createElement('dt'), dd=document.createElement('dd');
      dt.textContent=name;dd.textContent=value;dd.className=style;
      facts.append(dt,dd);
      ui.line('DEVICE',name+': '+value,style==='stop'?'error':style==='warn'?'warn':'ok');
    }
    id('review-note').textContent=found.stop||found.warning;
    id('review-note').hidden=!(found.stop||found.warning);
    id('review-title').textContent=found.stop?'Not on this device':'Your device';
    go.textContent=found.erase?'Erase everything and install':'Update and keep my data';
    go.className=found.erase?'danger':'action';
    id('review-buttons').hidden=!!found.stop;
    card.hidden=false;
    card.scrollIntoView({block:'nearest'});
    if(found.stop)return Promise.resolve(false);
    ui.stage(1,'Waiting for your decision',0);
    status.textContent='Compare what the installer found with the device in your hand, then decide.';
    return new Promise(done=>{
      const end=answer=>{id('review-buttons').hidden=true;go.onclick=stop.onclick=null;done(answer);};
      go.onclick=()=>end(true);stop.onclick=()=>end(false);
    });
  }
  async function flash(tool,parts,files,saved,attempt) {
    if (!ready() || attempt!==generation) return;
    if (!ui.lock()) return ui.line('USB','Stop monitoring before installing.','warn');
    const target=id('guide-device').selectedOptions[0].textContent;
    const keep=id('keep-data')?.checked!==false;
    // `old`: the version that still starts if the installation stops now (v0.1.257).
    let transport, port, loader, awake, before=null, old='', erased=false, verified=false, refused='', phase='USB connection';
    // Computed by the chip: the saved data itself never leaves the device.
    const digest=()=>loader.flashMd5sum(saved.offset,saved.bytes);
    container.hidden=true;
    id('device-review').hidden=true;
    checks.forEach(c=>c.disabled=true);
    id('keep-data').disabled=true;
    try {
      ui.stage(1,'Select the USB port');
      port=await navigator.serial.requestPort();
      ui.line('USB','Port selected. Connecting to bootloader…');
      transport=new tool.Transport(port,false);
      const terminal={clean(){},write:text=>ui.line('LOADER',text),writeLine:text=>ui.line('LOADER',text)};
      loader=new tool.ESPLoader({transport,baudrate:115200,terminal});
      const chip=await loader.main();
      if(loader.chip?.CHIP_NAME!=='ESP32-S3') throw Error('Unexpected chip. ESP32-S3 required.');
      ui.line('CHIP',chip,'ok');
      phase='final firmware check';
      const fresh=await (await request(path,AbortSignal.timeout(20000))).json();
      if(!valid(fresh)||JSON.stringify(fresh.builds[0].parts)!==JSON.stringify(parts))
        throw Error('Build changed. Reload before installing.');
      phase='device check';
      ui.stage(1,'Looking at the device');
      // It only reads, so one unclear answer is a reason to ask again (v0.1.261).
      const look=()=>check.inspect(loader,{board,version,parts,files,keep});
      const found=await look().catch(async e=>{
        ui.line('USB','No clear answer about '+(e.during||'the device')+': '+String(e.message||'').slice(0,120)+' Asking once more…','warn');
        await new Promise(r=>setTimeout(r,500));
        return look();
      }), erase=found.erase;
      if(!await review(found)||!ready()||attempt!==generation){
        // Out of the loader, back to what the device had.
        await restart(loader,port).catch(()=>{});
        refused=found.stop?'Not installed.':'Cancelled.';
        throw Error(found.stop||'You chose Cancel.');
      }
      // Still there after the wait? Until this answers, nothing has been changed.
      phase='USB connection';
      if(erase)await loader.readReg(STRAP);
      else before=await digest();
      writing=true;
      // A computer that falls asleep would cut the write short.
      awake=await navigator.wakeLock?.request('screen').catch(()=>null);
      status.textContent='Keep USB connected and leave this tab open until verification finishes.';
      if(erase){
        phase='erase'; erased=true;
        ui.stage(2,'Erasing flash');
        ui.line('ERASE','Full chip erase started. The screen may go dark.','warn');
        await loader.eraseFlash();
        ui.line('ERASE','Flash erased.','ok');
      }else{
        erased=true;  // writing starts now
        ui.stage(2,'Keeping saved data');
        ui.line('KEEP',found.old?'No full erase: the new version goes beside '+found.old+', which stays on the device.':'No full erase.','ok');
      }
      // An update goes beside the program that runs, and only a new version that
      // is complete is made the one to start. `needed`: without this one the
      // device cannot start at all, so a stop while it is written does matter.
      const steps=erase?parts.map((p,i)=>({part:i,address:p.offset,data:files[i].data})):found.steps;
      const name=s=>s.part===null?'Switch to the new version':labels[s.part];
      const matches=async s=>{
        if(s.part!==null)return (await loader.flashMd5sum(s.address,parts[s.part].bytes)).toLowerCase()===parts[s.part].md5;
        const row=await check.read(loader,s.address,32);
        return row.length===32&&row.every((v,i)=>v===s.data[i]);
      };
      const readBack=async s=>{if(!await matches(s))throw Error('Readback mismatch for '+name(s));};
      ui.stage(3,'Writing',0);
      for(const [i,step] of steps.entries()){
        const needed=!erase&&(step.part===0||step.part===1);
        phase='write';
        old=needed?'':found.old;
        let bucket=-1;
        await loader.writeFlash({fileArray:[{address:step.address,data:step.data}],flashMode:'keep',flashFreq:'keep',flashSize:'keep',
          eraseAll:false,compress:true,reportProgress(_,n,total){
            if(!(total>0))return;
            const pct=Math.min(100,Math.max(0,Math.floor(100*n/total)));
            ui.stage(3,(i+1)+'/'+steps.length+' · '+name(step),pct);
            if(Math.floor(pct/10)===bucket)return;
            bucket=Math.floor(pct/10);
            ui.line('WRITE',name(step)+' @ 0x'+step.address.toString(16)+' · '+pct+'%');
          }});
        // Before the next one builds on it.
        phase='readback verification';
        if(!erase)await readBack(step);
        old=found.old;
      }
      // All of it once more, with what was left alone because it is the same.
      const written=[...steps,...parts.map((p,i)=>({part:i,address:p.offset})).filter(p=>p.part!==2&&!steps.some(s=>s.part===p.part))];
      for(const [i,step] of written.entries()){
        ui.stage(4,'Checking '+name(step),Math.floor(i*100/written.length));
        await readBack(step);
        ui.line('VERIFY',name(step)+(step.part===null?' · read back, complete.':' · chip checksum matched.'),'ok');
      }
      const intact=erase||await digest()===before;
      if(!erase)ui.line('VERIFY','Contacts and settings · '+(intact?'unchanged.':'changed during the update. Check them on the device.'),intact?'ok':'error');
      verified=true;writing=false;
      id('after-install').open=true;
      showOutcome(target);
      status.textContent='Installed and verified'+(erase?'':intact?'; contacts and settings are unchanged':', but contacts and settings changed: check them on the device')+
        '. The device restarts now: look at its screen, then tell us below whether Meshable started. '+
        (found.old?'Leave it on for half a minute: then it keeps the new version. If the screen stays dark, tap RST once and it goes back to '+found.old+'.':
          'If the screen stays dark, tap RST once.');
      try {
        await ui.restartAndWatch(port, async()=>{await restart(loader,port);await Promise.race([transport.disconnect().catch(()=>{}),new Promise(r=>setTimeout(r,3000))]);transport=null;},version);
      } catch(e) {
        // The write is already verified; a lost boot log is not a failed install.
        ui.line('USB','Boot log unavailable ('+String(e.message||'USB closed').slice(0,120)+'). Check the device screen.','warn');
        ui.stage(-1,'Installed and verified · check the device screen',0);
      }
    } catch(e) {
      // Out of the loader, if USB still answers: what was there runs again.
      if(!verified&&!refused&&(old||!erased)&&loader?.chip?.CHIP_NAME==='ESP32-S3')await Promise.race([restart(loader,port).catch(()=>{}),new Promise(r=>setTimeout(r,3000))]);
      const message=verified?'Installed and verified. Check the device screen.':
        old?'Stopped during '+phase+'. The device still has '+old+' and your contacts and settings: if its screen stays dark, tap RST once. To update, connect it and install again.':
        erased?'Stopped during '+phase+'. The device cannot start until the installation is complete: check USB and install again.'+
          (before!==null?' Contacts and settings are still there: leave "Keep contacts and settings" ticked.':''):
        (refused||(e.name==='NotFoundError'?'USB selection cancelled.':'The '+phase+' stopped'+(e.during?' at the question about '+e.during:'')+'. Release BOOT and press RST if the screen stays dark.'))+' Nothing was changed.';
      ui.line(verified?'USB':'STOP',message+' '+String(e.message||'').slice(0,200),verified?'warn':'error');
      ui.stage(-1,message,0);
      status.textContent=message;
    } finally {
      writing=false;
      awake?.release().catch(()=>{});
      // Closing waits for the USB streams; a pulled cable must not leave this
      // page locked.
      if(transport)await Promise.race([transport.disconnect().catch(()=>{}),new Promise(r=>setTimeout(r,3000))]);
      ui.unlock();
      checks.forEach(c=>{c.disabled=false;c.checked=false;});
      id('keep-data').disabled=false;
      container.replaceChildren();
      updateCount();
      generation++;
    }
  }
  async function update(){
    const attempt=++generation;
    active?.abort();
    container.hidden=retry.hidden=true;
    container.replaceChildren();
    const remaining=checks.length-updateCount();
    if(!ready()){
      status.textContent=remaining===1?'One check left before firmware verification.':remaining+' checks left before firmware verification.';
      if(!ui.busy)ui.stage(0,'Review the installation checks',0);
      return;
    }
    if(!window.isSecureContext||!navigator.serial?.requestPort){
      status.textContent='Use Chrome or Edge on desktop over HTTPS.';return;
    }
    const controller=active=new AbortController(), signal=controller.signal;
    const timer=setTimeout(()=>controller.abort(),60000);
    try {
      status.textContent='Checking image sizes and SHA-256 digests…';
      if(!ui.busy)ui.stage(0,'Checking downloads');
      if(!path?.startsWith(prefix)||!/^[a-f0-9]{64}\/manifest\.json$/.test(path.slice(prefix.length)))throw Error('Invalid build link.');
      const data=await (await request(path,signal)).json();
      if(!valid(data))throw Error('Manifest does not match this device build.');
      const parts=data.builds[0].parts, files=[];
      for(const [i,p] of parts.entries()){
        const bytes=new Uint8Array(await (await request(p.path,signal)).arrayBuffer());
        const hash=Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',bytes)),v=>v.toString(16).padStart(2,'0')).join('');
        if(hash!==p.sha256||bytes.length!==p.bytes)throw Error('Download mismatch: '+labels[i]);
        if(attempt!==generation)return;
        files.push({address:p.offset,data:bytes});
        ui.line('CHECK',labels[i]+' · '+p.bytes.toLocaleString()+' bytes · SHA-256 matched.','ok');
      }
      const {saved}=check.plan(board,version,parts,files);
      ui.line('CHECK','Meshable '+version+' for the '+check.name(board)+' · saved data lies outside all three images.','ok');
      status.textContent='Loading USB tools…';
      const tool=await Promise.race([import('/static/esptool-js-0-7-1.js'),
        new Promise((_,reject)=>signal.addEventListener('abort',()=>reject(Error('Timeout')),{once:true}))]);
      if(attempt!==generation||!ready()||signal.aborted)return;
      if(!tool.ESPLoader||!tool.Transport)throw Error('USB tool unavailable.');
      const button=document.createElement('button');
      button.type='button';button.className='action';button.textContent='Connect USB and look at the device';
      button.onclick=()=>flash(tool,parts,files,saved,attempt);
      container.append(button);container.hidden=false;
      if(!ui.busy)ui.stage(1,'Ready to connect',0);
      status.textContent='Connecting may restart the device. The installer looks at it first and asks before it changes anything.';
    } catch(e) {
      if(attempt!==generation)return;
      status.textContent=(signal.aborted?'Download timed out.':e.message)+' No write started.';
      ui.line('CHECK',status.textContent,'error');
      if(!ui.busy)ui.stage(-1,'Preparation stopped',0);
      retry.hidden=false;
    } finally {clearTimeout(timer);if(active===controller)active=null;}
  }
  window.addEventListener('beforeunload',e=>{if(writing){e.preventDefault();e.returnValue='';}});
  retry.addEventListener('click',update);
  checks.forEach(c=>{c.checked=false;c.addEventListener('change',update);});
  window.addEventListener('pageshow',e=>{if(e.persisted){checks.forEach(c=>c.checked=false);update();}});
})();
