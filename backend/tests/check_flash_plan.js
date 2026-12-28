const assert=require('node:assert/strict');
const {webcrypto,createHash}=require('node:crypto');
const {validate,verify}=require('../app/static/flash-plan.js');
const digest=b=>createHash('sha256').update(b).digest('hex');
function image(){
  const b=Buffer.alloc(48);b[0]=0xe9;b[1]=1;b[2]=2;b[3]=0x4f;b[12]=9;b[23]=1;
  b.writeUInt32LE(0x3fc80000,24);b.writeUInt32LE(4,28);b.set([1,2,3,4],32);b[47]=0xef^1^2^3^4;
  return Buffer.concat([b,createHash('sha256').update(b).digest()]);
}
function table(){const b=Buffer.alloc(64,255);b.fill(0,0,32);b.writeUInt16LE(0x50aa,0);b.writeUInt32LE(0x10000,4);b.writeUInt32LE(0x180000,8);return b;}
// Two program places and the record of which one starts, as from v0.1.257.
const slots=[[1,2,0x9000,0x6000],[0,16,0x10000,0x300000],[0,17,0x310000,0x300000],[1,0,0x610000,0x2000]];
function rows(list){const b=Buffer.alloc(32*(list.length+1),255);
  list.forEach(([type,kind,offset,size],i)=>{b.fill(0,32*i,32*i+32);b.writeUInt16LE(0x50aa,32*i);b[32*i+2]=type;b[32*i+3]=kind;b.writeUInt32LE(offset,32*i+4);b.writeUInt32LE(size,32*i+8);});return b;}
function fixture(data=[image(),table(),image()]){
  const parts=['bootloader.bin','partition-table.bin','meshable_native_probe.bin'].map((file,i)=>({file,offset:[0,32768,65536][i],bytes:data[i].length,sha256:digest(data[i])}));
  const files=parts.map((p,i)=>({name:p.file,size:p.bytes,arrayBuffer:async()=>Uint8Array.from(data[i]).buffer}));
  const plan={schema:1,classification:'compile-only; not approved for flashing',device:'lilygo-tlora-pager-lr1121',chip:'ESP32-S3',flash_bytes:16777216,settings:{flash_mode:'dio',flash_size:'16MB',flash_freq:'80m'},parts};return {plan,files};
}
(async()=>{
  const {plan,files}=fixture();
  assert.equal((await verify(plan,files,webcrypto.subtle)).length,3);
  for(const mutation of [p=>p.classification='release',p=>p.parts[1].offset=0,p=>p.parts[2].file='../../app.bin',p=>p.parts[2].offset=65537,p=>p.parts[2].bytes=16777216,p=>p.parts[0].sha256='bad',p=>p.settings.erase_all=true,p=>p.parts[0].sha256=[p.parts[0].sha256]]){const bad=structuredClone(plan);mutation(bad);assert.throws(()=>validate(bad));}
  await assert.rejects(verify(plan,files.slice(0,2),webcrypto.subtle));
  await assert.rejects(verify(plan,[{...files[0],arrayBuffer:async()=>new Uint8Array(files[0].size).buffer},...files.slice(1)],webcrypto.subtle),/SHA-256 mismatch/);
  await assert.rejects(verify(plan,[files[0],files[0],files[2]],webcrypto.subtle));
  for(const mutate of [b=>b.subarray(0,24),b=>{b[1]=0;return b;},b=>{b.writeUInt32LE(0xffffffff,28);return b;},b=>{b[36]=1;return b;},b=>{b[47]^=1;return b;},b=>{b[79]^=1;return b;},b=>Buffer.concat([b,Buffer.from([0])])]){
    const f=fixture([mutate(image()),table(),image()]);await assert.rejects(verify(f.plan,f.files,webcrypto.subtle));
  }
  for(const mutate of [b=>{b[0]=0;return b;},b=>{b.writeUInt32LE(0x20000,4);return b;},b=>{b[63]=0;return b;},b=>b.subarray(0,32)]){
    const f=fixture([image(),mutate(table()),image()]);await assert.rejects(verify(f.plan,f.files,webcrypto.subtle));
  }
  const layout=async list=>{const f=fixture([image(),rows(list),image()]);return verify(f.plan,f.files,webcrypto.subtle);};
  assert.equal((await layout(slots)).length,3);
  for(const bad of [slots.slice(0,2),slots.slice(0,3),[slots[0],slots[1],slots[3]],[...slots,[0,0,0x620000,0x10000]],[...slots,[0,18,0x620000,0x300000]],
    [slots[0],slots[1],[0,17,0x310000,0x200000],slots[3]],[slots[0],slots[1],[0,16,0x310000,0x300000],slots[3]],[...slots.slice(0,3),[1,0,0x610000,0x1000]],
    [[0,0,0x10000,0x180000],slots[3]],[slots[0],[0,16,0x20000,0x2f0000],[0,17,0x310000,0x2f0000],slots[3]],[slots[0],[0,17,0x10000,0x300000],[0,16,0x310000,0x300000],slots[3]]])
    await assert.rejects(layout(bad),/program place|its partition/);
  console.log('Private flash plan: matching-hash malformed images and partition layouts rejected; browser MD5 not checked. No hardware or release proof.');
})().catch(e=>{console.error(e);process.exitCode=1});
