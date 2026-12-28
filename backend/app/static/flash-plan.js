"use strict";
// Local preflight only: no network, USB, persistence, or release authority.
const MeshablePlan = (() => {
  const names = ['bootloader.bin','partition-table.bin','meshable_native_probe.bin'];
  const max = 16 * 1024 * 1024;
  const keys = (o, ks) => o && typeof o === 'object' && !Array.isArray(o) && Object.keys(o).length === ks.length && ks.every(k=>Object.hasOwn(o,k));
  function validate(plan) {
    if (!keys(plan,['schema','classification','device','chip','flash_bytes','settings','parts']) || plan.schema!==1 || plan.classification!=='compile-only; not approved for flashing' || plan.device!=='lilygo-tlora-pager-lr1121' || plan.chip!=='ESP32-S3' || plan.flash_bytes!==max || !keys(plan.settings,['flash_mode','flash_size','flash_freq']) || plan.settings.flash_size!=='16MB' || !['qio','qout','dio','dout'].includes(plan.settings.flash_mode) || !['20m','26m','40m','80m'].includes(plan.settings.flash_freq) || !Array.isArray(plan.parts) || plan.parts.length!==3) throw Error('Invalid private candidate plan.');
    const seen=new Set(); let end=0;
    for (const part of plan.parts) {
      if (!keys(part,['file','offset','bytes','sha256']) || !names.includes(part.file) || seen.has(part.file) || !Number.isSafeInteger(part.offset) || part.offset<end || part.offset%4096!==0 || !Number.isSafeInteger(part.bytes) || part.bytes<=0 || part.offset+part.bytes>max || typeof part.sha256!=='string' || !/^[a-f0-9]{64}$/.test(part.sha256)) throw Error('Invalid or overlapping flash region.');
      seen.add(part.file); end=Math.ceil((part.offset+part.bytes)/4096)*4096;
    }
    if (plan.parts[0].file!=='bootloader.bin'||plan.parts[0].offset!==0||plan.parts[1].file!=='partition-table.bin'||plan.parts[1].bytes>4096||plan.parts[2].file!=='meshable_native_probe.bin'||plan.parts[2].offset%65536!==0) throw Error('Unexpected native layout.');
    return plan.parts;
  }
  // Unsigned image envelope only. Neither the XOR nor SHA-256 establishes authority.
  async function verifyImage(buf, subtle) {
    const a=new Uint8Array(buf), d=new DataView(buf);
    if(a.length<24 || a.length>max || a[0]!==0xe9 || d.getUint16(12,true)!==9) throw Error('Invalid ESP32-S3 image header.');
    if(a[1]<1 || a[1]>16 || a[2]>3 || (a[3]>>4)>7 || ![0,1,2,15].includes(a[3]&15) || a[23]>1) throw Error('Invalid image header fields.');
    let cursor=24, checksum=0xef;
    for(let i=0;i<a[1];i++){
      if(cursor+8>a.length) throw Error('Truncated segment header.');
      const address=d.getUint32(cursor,true), size=d.getUint32(cursor+4,true);cursor+=8;
      if(size%4 || size>a.length-cursor || address+size>4294967296) throw Error('Invalid segment extent.');
      for(let j=cursor;j<cursor+size;j++) checksum^=a[j];
      cursor+=size;
    }
    const footer=cursor|15,end=footer+1;
    if(a.length!==end+32*a[23] || a.subarray(cursor,footer).some(x=>x!==0) || a[footer]!==checksum) throw Error('Invalid image padding, checksum or trailing bytes.');
    if(a[23]){
      const digest=new Uint8Array(await subtle.digest('SHA-256',a.subarray(0,end)));
      if(digest.some((x,i)=>x!==a[end+i])) throw Error('Invalid appended image SHA-256.');
    }
  }
  // Web Crypto has no MD5. Check table structure here; the private server checks MD5 if present.
  function verifyPartition(buf, tableOffset, app) {
    const a=new Uint8Array(buf), d=new DataView(buf), spans=[], programs=new Map(), records=[];
    if(!a.length || a.length>4096 || a.length%32) throw Error('Invalid partition table length.');
    let ended=false;
    for(let i=0;i<a.length;i+=32){
      const entry=a.subarray(i,i+32);
      if(entry.every(x=>x===255) || (entry[0]===0xeb && entry[1]===0xeb)){
        const md5=entry[0]===0xeb;
        if(md5 && !entry.subarray(2,16).every(x=>x===255)) throw Error('Invalid partition MD5 marker.');
        if(!a.subarray(i+(md5?32:0)).every(x=>x===255)) throw Error('Unexpected partition tail.');
        ended=true;break;
      }
      const type=entry[2], subtype=entry[3], offset=d.getUint32(i+4,true), size=d.getUint32(i+8,true);
      if(d.getUint16(i,true)!==0x50aa || !size || offset%4096 || size%4096 || offset<tableOffset+4096 || offset+size>max || (type===0 && offset%65536)) throw Error('Invalid partition extent.');
      spans.push([offset,offset+size]);
      if(type===0){if(programs.has(subtype))throw Error('Two program places of the same kind.');programs.set(subtype,[offset,size]);}
      else if(type===1 && subtype===0)records.push(size);
    }
    spans.sort((x,y)=>x[0]-y[0]);
    if(!ended || spans.some((s,i)=>i>0 && spans[i-1][1]>s[0])) throw Error('Expected a complete nonoverlapping table.');
    // One place for the program (kind 0), or two (16 and 17) and the record of which one starts.
    const [one,first,second]=[0,16,17].map(kind=>programs.get(kind));
    if(!(one && programs.size===1 && !records.length) && !(first && second && programs.size===2 && first[1]===second[1] && records.length===1 && records[0]===8192))
      throw Error('Expected one program place, or two of the same size and their record.');
    const [at,room]=one||first;
    if(at!==app.offset || app.bytes>room) throw Error('Application outside its partition.');
  }
  async function verify(plan, files, subtle) {
    const parts=validate(plan);
    if (files.length!==3 || new Set(files.map(f=>f.name)).size!==3) throw Error('Select exactly the three named binary files.');
    for (const p of parts) {
      const f=files.find(x=>x.name===p.file);
      if (!f || f.size!==p.bytes) throw Error('Missing file or size mismatch: '+p.file);
      const buf=await f.arrayBuffer();
      if (buf.byteLength!==p.bytes) throw Error('File changed: '+p.file);
      const digest=Array.from(new Uint8Array(await subtle.digest('SHA-256',buf)),b=>b.toString(16).padStart(2,'0')).join('');
      if (digest!==p.sha256) throw Error('SHA-256 mismatch: '+p.file);
      if (p.file==='partition-table.bin') verifyPartition(buf,p.offset,parts[2]);
      else await verifyImage(buf,subtle);
    }
    return parts;
  }
  return {validate,verify};
})();
if(typeof module!=='undefined') module.exports=MeshablePlan;
if(typeof document!=='undefined') (()=>{
  const plan=document.getElementById('plan-file'), bins=document.getElementById('plan-binaries'), status=document.getElementById('plan-status'), button=document.getElementById('verify-plan'), output=document.getElementById('plan-parts');
  let generation=0;
  function reset(){generation++;output.textContent='';status.textContent='Choose the private plan and its three files.';button.disabled=!plan.files.length||bins.files.length!==3||!globalThis.crypto?.subtle;}
  plan.addEventListener('change',reset);bins.addEventListener('change',reset);
  button.addEventListener('click',async()=>{
    const seq=++generation;button.disabled=true;output.textContent='';status.textContent='Checking sizes, offsets and SHA-256…';
    try{
      if(plan.files.length!==1||plan.files[0].size>65536)throw Error('Plan too large or missing.');
      const planFile=plan.files[0], selected=Array.from(bins.files);
      const data=JSON.parse(await planFile.text());
      if(seq!==generation)return;
      const parts=await MeshablePlan.verify(data,selected,crypto.subtle);
      if(seq!==generation)return;
      output.textContent=parts.map(p=>`${p.file}  @ 0x${p.offset.toString(16)}  ·  ${p.bytes} bytes`).join('\n');
      status.textContent='Hashes, image envelopes and partition layout match. Partition MD5 (if present) requires private server verification. Compile-only — NOT approval to flash.';
    }catch(e){if(seq===generation)status.textContent='Check failed: '+e.message;}
    finally{if(seq===generation)button.disabled=false;}
  });
  reset();if(!globalThis.crypto?.subtle)status.textContent='Secure context required (HTTPS or localhost).';
})();
