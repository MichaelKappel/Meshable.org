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
    return REPORT+'?'+query.toString();
  }
  function showOutcome(target) {
    const box = id('install-outcome');
    if (!box) return;
    try {
      [['report-started','Started and works'],['report-problems','Started with problems'],['report-failed','Did not start']]
        .forEach(([name,result]) => { const a = id(name); if (a) a.href = reportLink(target, result); });
    } catch { /* the template's plain report link remains */ }
    box.hidden = false;
  }
  const prefix = '/api/v1/experimental/' + (board==='deck'?'deck/':'');
  const names = ['bootloader.bin','partition-table.bin','meshable_native_probe.bin'];
  const labels = ['Bootloader','Partition table','Meshable OS'];
  const ui = window.flashConsole;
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
  async function flash(tool,parts,files,attempt) {
    if (!ready() || attempt!==generation) return;
    if (!ui.lock()) return ui.line('USB','Stop monitoring before installing.','warn');
    const target=id('guide-device').selectedOptions[0].textContent;
    // Update (v0.1.219): keep contacts, device ID and settings when the device
    // already has exactly this partition layout; otherwise erase everything.
    const keep=id('keep-data')?.checked!==false;
    let transport, port, erased=false, verified=false, phase='USB connection';
    container.hidden=true;
    checks.forEach(c=>c.disabled=true);
    try {
      ui.stage(1,'Select the USB port');
      port=await navigator.serial.requestPort();
      ui.line('USB','Port selected. Connecting to bootloader…');
      transport=new tool.Transport(port,false);
      const terminal={clean(){},write:text=>ui.line('LOADER',text),writeLine:text=>ui.line('LOADER',text)};
      const loader=new tool.ESPLoader({transport,baudrate:115200,terminal});
      const chip=await loader.main();
      if(loader.chip?.CHIP_NAME!=='ESP32-S3') throw Error('Unexpected chip. ESP32-S3 required.');
      ui.line('CHIP',chip+' · check the exact board on the device.','ok');
      phase='final firmware check';
      const fresh=await (await request(path,AbortSignal.timeout(20000))).json();
      if(!valid(fresh)||JSON.stringify(fresh.builds[0].parts)!==JSON.stringify(parts))
        throw Error('Build changed. Reload before installing.');
      let erase=true;
      if(keep){
        phase='layout check';
        ui.line('KEEP','Reading the partition layout on the device…');
        const current=await loader.readFlash(parts[1].offset,parts[1].bytes);
        const same=current?.length===files[1].data.length&&files[1].data.every((b,i)=>current[i]===b);
        erase=!same;
        ui.line('KEEP',same?'Same layout: contacts, device ID and settings stay on the device.':
          'Different layout on the device: this install must erase everything.',same?'ok':'warn');
      }
      const question=erase?
        'Erase the entire flash and install Meshable '+version+' on '+target+'? All existing firmware, keys, messages and settings will be lost. The ESP32-S3 chip cannot identify the board variant.':
        'Update '+target+' to Meshable '+version+' and keep contacts, the device ID and settings? The bootloader, partition table and app are replaced; saved data is not erased. The ESP32-S3 chip cannot identify the board variant.';
      if (!ready() || attempt!==generation || !window.confirm(question))
        throw Error(erase?'Cancelled before erase.':'Cancelled before update.');
      writing=true;
      status.textContent='Keep USB connected and leave this tab open until verification finishes.';
      if(erase){
        phase='erase'; erased=true;
        ui.stage(2,'Erasing flash');
        ui.line('ERASE','Full chip erase started. The screen may go dark.','warn');
        await loader.eraseFlash();
        ui.line('ERASE','Flash erased.','ok');
      }else{
        erased=true;  // writing starts now: a stop leaves the device needing a retry
        ui.stage(2,'Keeping saved data');
        ui.line('KEEP','No full erase: only the three images are rewritten.','ok');
      }
      phase='write';
      let last=-1, bucket=-1;
      ui.stage(3,'Writing bootloader',0);
      await loader.writeFlash({fileArray:files,flashMode:'keep',flashFreq:'keep',flashSize:'keep',
        eraseAll:false,compress:true,reportProgress(i,n,total){
          if(!files[i]||!(total>0))return;
          const pct=Math.min(100,Math.max(0,Math.floor(100*n/total)));
          ui.stage(3,(i+1)+'/3 · '+labels[i],pct);
          if(last!==i || Math.floor(pct/10)!==bucket){
            ui.line('WRITE',labels[i]+' @ 0x'+files[i].address.toString(16)+' · '+pct+'%');
            last=i;bucket=Math.floor(pct/10);
          }
        }});
      phase='readback verification';
      for(const [i,p] of parts.entries()){
        ui.stage(4,'Checking '+labels[i],Math.floor(i*100/3));
        const digest=await loader.flashMd5sum(p.offset,p.bytes);
        if(digest.toLowerCase()!==p.md5) throw Error('Readback mismatch for '+labels[i]);
        ui.line('VERIFY',labels[i]+' · chip checksum matched.','ok');
      }
      verified=true;writing=false;
      id('after-install').open=true;
      showOutcome(target);
      status.textContent='Installed and verified. The device restarts now: look at its screen, then tell us below whether Meshable started. If the screen stays dark, tap RST once.';
      try {
        await ui.restartAndWatch(port, async()=>{await restart(loader,port);await Promise.race([transport.disconnect().catch(()=>{}),new Promise(r=>setTimeout(r,3000))]);transport=null;});
      } catch(e) {
        // The write is already verified; a lost boot log is not a failed install.
        ui.line('USB','Boot log unavailable ('+String(e.message||'USB closed').slice(0,120)+'). Check the device screen.','warn');
        ui.stage(-1,'Installed and verified · check the device screen',0);
      }
    } catch(e) {
      const message=verified?'Installed and verified. Check the device screen.':
        erased?'Stopped during '+phase+'. Keep the device in recovery mode and retry after checking USB.':
        (e.name==='NotFoundError'?'USB selection cancelled.':phase+' stopped. Release BOOT and press RST if needed.')+' No erase started.';
      ui.line(verified?'USB':'STOP',message+' '+String(e.message||'').slice(0,200),verified?'warn':'error');
      ui.stage(-1,message,0);
      status.textContent=message;
    } finally {
      writing=false;
      // Closing waits for the USB streams; a pulled cable must not leave this
      // page locked.
      if(transport)await Promise.race([transport.disconnect().catch(()=>{}),new Promise(r=>setTimeout(r,3000))]);
      ui.unlock();
      checks.forEach(c=>{c.disabled=false;c.checked=false;});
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
      status.textContent='Loading USB tools…';
      const tool=await Promise.race([import('/static/esptool-js-0-7-1.js'),
        new Promise((_,reject)=>signal.addEventListener('abort',()=>reject(Error('Timeout')),{once:true}))]);
      if(attempt!==generation||!ready()||signal.aborted)return;
      if(!tool.ESPLoader||!tool.Transport)throw Error('USB tool unavailable.');
      const button=document.createElement('button');
      button.type='button';button.className='action';button.textContent=id('keep-data')?.checked!==false?'Connect USB and review update':'Connect USB and review erase';
      button.onclick=()=>flash(tool,parts,files,attempt);
      container.append(button);container.hidden=false;
      if(!ui.busy)ui.stage(1,'Ready to connect',0);
      status.textContent=id('keep-data')?.checked!==false?'Connection may restart the device. You confirm the update after chip detection.':
        'Connection may restart the device. Confirm the full erase after chip detection.';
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
