// device-check.js against the binary layouts it reads and every answer a chip can give.
const assert=require('node:assert/strict'), vm=require('node:vm'), fs=require('node:fs');
const window={};
vm.runInNewContext(fs.readFileSync(__dirname+'/../app/static/device-check.js','utf8'),{window});
const {plan,inspect,choose,partitions,program,newer,name,md5}=window.deviceCheck;
const plain=value=>JSON.parse(JSON.stringify(value));
const hex=text=>Buffer.from(text.replace(/\s/g,''),'hex');

// Two tables from ESP-IDF's own tools (research report A09, section S07.1).
const single=Buffer.concat([hex(`
  AA500102 00900000 00600000 6E767300 00000000 00000000 00000000 00000000
  AA500101 00F00000 00100000 7068795F 696E6974 00000000 00000000 00000000
  AA500000 00000100 00001000 66616374 6F727900 00000000 00000000 00000000
  EBEBFFFF FFFFFFFF FFFFFFFF FFFFFFFF F4AD4F45 38564B5D 7435B62C 75B69524`),Buffer.alloc(2944,0xff)]);
const twoSlots=Buffer.concat([hex(`
  AA500102 00900000 00600000 6E767300 00000000 00000000 00000000 00000000
  AA500100 00F00000 00200000 6F746164 61746100 00000000 00000000 00000000
  AA500010 00000200 00002000 6F74615F 30000000 00000000 00000000 00000000
  AA500011 00002200 00002000 6F74615F 31000000 00000000 00000000 00000000`),Buffer.alloc(2944,0xff)]);
// v0.1.256.
const larger=Buffer.concat([hex(`
  AA500102 00900000 00600000 6E767300 00000000 00000000 00000000 00000000
  AA500101 00F00000 00100000 7068795F 696E6974 00000000 00000000 00000000
  AA500000 00000100 00003000 66616374 6F727900 00000000 00000000 00000000
  EBEBFFFF FFFFFFFF FFFFFFFF FFFFFFFF F96F80F4 36E81551 98CBB5D5 10B6EC13`),Buffer.alloc(2944,0xff)]);
// What Meshable has since v0.1.257, as gen_esp32part.py makes it of partitions.txt.
const current=Buffer.concat([hex(`
  AA500102 00900000 00600000 6E767300 00000000 00000000 00000000 00000000
  AA500101 00F00000 00100000 7068795F 696E6974 00000000 00000000 00000000
  AA500010 00000100 00003000 6F74615F 30000000 00000000 00000000 00000000
  AA500011 00003100 00003000 6F74615F 31000000 00000000 00000000 00000000
  AA500100 00006100 00200000 6F746164 61746100 00000000 00000000 00000000
  EBEBFFFF FFFFFFFF FFFFFFFF FFFFFFFF B86958E9 459A0903 609B4F2F EFD0B299`),Buffer.alloc(2880,0xff)]);
{
  const rows=fs.readFileSync(__dirname+'/../../firmware/native-idf/partitions.txt','utf8').split('\n').filter(l=>l&&l[0]!=='#').map(l=>l.split(',').map(v=>v.trim()));
  assert.deepEqual(plain(partitions(current)).map(r=>[r.name,r.offset,r.bytes]),rows.map(r=>[r[0],Number(r[3]),Number(r[4])]));
}
assert.deepEqual(plain(partitions(single)),[
  {type:1,kind:2,offset:0x9000,bytes:0x6000,name:'nvs'},
  {type:1,kind:1,offset:0xf000,bytes:0x1000,name:'phy_init'},
  {type:0,kind:0,offset:0x10000,bytes:0x100000,name:'factory'}]);
assert.deepEqual(plain(partitions(twoSlots)).map(r=>r.name),['nvs','otadata','ota_0','ota_1']);
assert.equal(partitions(Buffer.alloc(3072,0xff)).length,0);
assert.equal(partitions(single.subarray(0,40)).length,1);  // cut short: whole rows only

function image(project,version,size=4096){
  const b=Buffer.alloc(size);b[0]=0xe9;b.writeUInt32LE(0xabcd5432,32);b.write(version,48);b.write(project,80);return b;
}
const ours='meshable_native_probe';
assert.deepEqual(plain(program(image(ours,'0.1.249-pager'))),{name:ours,meshable:true,version:'0.1.249',board:'pager'});
assert.deepEqual(plain(program(image(ours,'1'))),{name:ours,meshable:true,version:'',board:''});  // before v0.1.249
assert.deepEqual(plain(program(image('blink','0.1.249-pager'))),{name:'blink',meshable:false,version:'',board:''});
assert.equal(program(image('a\x01<b>\x7f','1')).name,'a<b>');
for(const bad of [null,Buffer.alloc(287),Buffer.alloc(288,0xff),(()=>{const b=image(ours,'1');b[32]=0;return b;})()])assert.equal(program(bad),null);
for(const [a,b,want] of [['0.1.250','0.1.249',true],['0.1.249','0.1.249',false],['0.1.99','0.1.249',false],['0.2.0','0.1.999',true],['1.0.0','0.9.9',true]])assert.equal(newer(a,b),want);

// Which program starts. The checksums are those ESP-IDF writes.
const entry=(count,state)=>{const b=Buffer.alloc(32,0xff);b.writeUInt32LE(count,0);b.writeUInt32LE(state,24);
  b.writeUInt32LE({1:0x4743989a,2:0x55f63774,3:0xed4a5011,4:0x709d68a8,5:0xc8210fcd}[count],28);return b;};
const blank=Buffer.alloc(32,0xff), NEW=0, TRYING=1, GOOD=2, INVALID=3, CALLED_OFF=4, UNKNOWN=0xffffffff;
const damaged=count=>{const b=entry(count,GOOD);b[28]^=1;return b;};
for(const [why,rows,runs,sector,count] of [
  ['never updated',[blank,blank],0,0,2], ['started once',[entry(1,GOOD),blank],0,1,2], ['the second one runs',[entry(1,GOOD),entry(2,GOOD)],1,0,3],
  ['back in the first',[entry(3,GOOD),entry(2,GOOD)],0,1,4], ['and on',[entry(3,GOOD),entry(4,GOOD)],1,0,5],
  ['the new one never started',[entry(1,GOOD),entry(2,NEW)],0,1,4], ['the new one is on trial',[entry(1,GOOD),entry(2,TRYING)],0,1,4],
  ['the new one was called off',[entry(1,GOOD),entry(2,CALLED_OFF)],0,1,4], ['it said itself that it does not work',[entry(1,GOOD),entry(2,INVALID)],0,1,4],
  ['called off, and no row for the old one',[blank,entry(2,CALLED_OFF)],0,1,4], ['the same in the other sector',[entry(2,NEW),blank],0,0,4],
  ['written by firmware without trials',[entry(1,UNKNOWN),entry(2,UNKNOWN)],1,0,3], ['a damaged row does not count',[entry(1,GOOD),damaged(2)],0,1,2],
  ['a number of zero',[entry(1,GOOD),Buffer.alloc(32)],0,1,2], ['the first one failed later',[entry(3,CALLED_OFF),entry(2,GOOD)],1,0,5]]){
  const c=choose(rows);
  assert.deepEqual([c.runs,c.next,c.sector],[runs,1-runs,sector],why);
  const row=Buffer.from(c.data);assert.equal(row.length,4096);assert.deepEqual(row.subarray(0,32),entry(count,NEW),why);assert.ok(row.subarray(32).every(v=>v===0xff));
  assert.equal((count-1)%2,c.next,why);  // ESP-IDF's rule
}

// The build against itself.
const version='0.1.249';
const files=(app=image(ours,version+'-pager'),table=current)=>[{data:Buffer.from('boot')},{data:table},{data:app}];
const parts=(change={})=>[0,0x8000,0x10000].map((offset,i)=>({offset,bytes:[20000,3072,800000][i],md5:'aa',...change[i]}));
{
  const {saved,places,record}=plain(plan('pager',version,parts(),files()));
  assert.deepEqual(saved,{type:1,kind:2,offset:0x9000,bytes:0x6000,name:'nvs'});
  assert.deepEqual([...places,record].map(r=>[r.name,r.offset,r.bytes]),[['ota_0',0x10000,0x300000],['ota_1',0x310000,0x300000],['otadata',0x610000,0x2000]]);
}
const changed=(at,value)=>{const b=Buffer.from(current);b.writeUInt32LE(value,at);return b;};
for(const [words,p,f,board='pager'] of [
  [/no two places/,parts(),files(undefined,single)],[/no two places/,parts(),files(undefined,larger)],
  [/no two places/,parts(),files(undefined,changed(3*32+8,0x200000))],[/no two places/,parts(),files(undefined,changed(4*32+8,0x1000))],
  [/does not fit/,parts(),files(undefined,twoSlots)],
  [/no place for saved data/,parts(),files(undefined,Buffer.alloc(3072,0xff))],
  [/overwrite saved data/,parts({1:{bytes:4097}}),files()],
  [/overwrite saved data/,parts({0:{offset:0xe000,bytes:1}}),files()],
  [/does not fit/,parts({2:{bytes:0x300001}}),files()],
  [/does not fit/,parts({2:{offset:0x20000}}),files()],
  [/not Meshable 0.1.249 for the T-Deck Plus/,parts(),files(),'deck'],
  [/not Meshable/,parts(),files(image(ours,'0.1.248-pager'))],
  [/not Meshable/,parts(),files(image(ours,'1'))],
  [/not Meshable/,parts(),files(image('blink','0.1.249-pager'))]])assert.throws(()=>plan(board,version,p,f),words);
assert.equal(name('deck'),'T-Deck Plus');

// The device. `calls` proves that nothing but reads is ever asked for. `app`
// is the program in the first place, `second` the one in the other.
const nothing=Buffer.alloc(288,0xff), READS=[['read',0x610000,32],['read',0x610000,32],['read',0x611000,32],['read',0x611000,32]];
let looks=0;
const hash=b=>require('node:crypto').createHash('md5').update(b).digest();
async function look({board='pager',keep=true,crypt=0,flags={},restricted=false,size='16MB',memory=board==='deck'?1:0,digest='AA',table=current,
    app=image(ours,'0.1.248-'+board),second=nothing,rows=[blank,blank],boot='AA',flicker=false,spoil=false}={}){
  const calls=[];let asked=0,last=null;looks++;
  const at=offset=>offset===0x8000?table:offset===0x610000?rows[0]:offset===0x611000?rows[1]:offset===0x310000?second:app;
  const loader={secureDownloadMode:restricted,async getSecurityInfo(){return {flashCryptCnt:crypt,parsedFlags:flags};},
    async detectFlashSize(){return size;},chip:{async getPsramCap(){return memory;}},
    // The loader's checksum after each read; `spoil`: a byte changed on the way.
    transport:{async read(ms){assert.ok(ms>0&&last);const sum=hash(last);last=null;return sum;}},
    async flashMd5sum(at,n){calls.push(['md5',at,n]);return at===0?boot:digest;},
    async readFlash(offset,n){assert.equal(last,null,'the checksum of the read before was not taken');
      calls.push(['read',offset,n]);const b=Buffer.from(at(offset).subarray(0,n));if(flicker&&offset===0x611000&&asked++)b[5]^=4;last=Buffer.from(b);if(spoil)b[7]^=1;return b;}};
  const found=await inspect(new Proxy(loader,{get(t,k){assert.ok(k in t,'asked for '+String(k));return t[k];}}),
    {board,version,parts:parts(),files:files(image(ours,version+'-'+board)),keep});
  const facts=Object.fromEntries(found.facts.map(f=>[f.name,f.value+'|'+f.style]));
  return {...found,facts,calls:plain(calls),steps:Array.from(found.steps,s=>[s.part,s.address]),data:Array.from(found.steps,s=>Buffer.from(s.data))};
}
(async()=>{
  let r=await look();
  assert.deepEqual([r.stop,r.erase,r.warning,r.old],['',false,'','Meshable 0.1.248']);
  assert.deepEqual(r.facts,{'Chip lock':'None|ok','Flash memory':'16 MB|ok','Chip':'Right for the T-LoRa Pager|ok','Installed now':'Meshable 0.1.248|ok','Contacts and settings':'Stay on the device|ok',
    'If the new version fails':'The device goes back to Meshable 0.1.248|ok'});
  // Equal by the chip's checksum: the table is not read, saved data never is.
  assert.deepEqual(r.calls,[['md5',0x8000,3072],...READS,['read',0x10000,288],['md5',0,20000]]);
  // Beside the program that runs, and only then the row that starts it.
  assert.deepEqual(r.steps,[[2,0x310000],[null,0x610000]]);
  assert.deepEqual(r.data[0],image(ours,version+'-pager'));assert.deepEqual(r.data[1].subarray(0,32),entry(2,NEW));
  // Once more from there: into the first place again. What counts is the program that runs.
  r=await look({rows:[entry(1,GOOD),entry(2,GOOD)],second:image(ours,'0.1.247-pager'),boot:'bb'});
  assert.deepEqual(r.steps,[[2,0x10000],[0,0],[null,0x610000]]);assert.equal(r.old,'Meshable 0.1.247');assert.equal(r.facts['Installed now'],'Meshable 0.1.247|ok');
  assert.deepEqual(r.calls.at(-2),['read',0x310000,288]);
  // Interrupted after the new program: the same place again, never the one that runs.
  for(const state of [NEW,TRYING,CALLED_OFF]){
    r=await look({rows:[entry(1,GOOD),entry(2,state)],second:image(ours,'0.1.249-pager')});
    assert.deepEqual(r.steps,[[2,0x310000],[null,0x611000]]);assert.equal(r.old,'Meshable 0.1.248');
  }
  await assert.rejects(look({flicker:true}),/contradicting answers/);
  await assert.rejects(look({spoil:true}),e=>/contradicting answers/.test(e.message)&&e.during==='which program starts');
  // MD5 as Node computes it, around every edge of its blocks.
  for(const n of [0,1,3,31,32,55,56,57,63,64,65,119,120,128,288,3072,4096]){
    const b=require('node:crypto').randomBytes(n);assert.deepEqual(Buffer.from(md5(b)),hash(b),String(n));
  }
  r=await look({board:'deck'});assert.equal(r.facts.Chip,'Right for the T-Deck Plus|ok');assert.equal(r.erase,false);

  for(const crypt of [1,2,4,7]){r=await look({crypt});assert.match(r.stop,/unusable for good/);assert.equal(r.facts['Chip lock'],'flash encryption|stop');assert.deepEqual(r.calls,[]);}
  for(const crypt of [0,3,5,6])assert.equal((await look({crypt})).stop,'');
  assert.equal((await look({flags:{SECURE_BOOT_EN:true},restricted:true})).facts['Chip lock'],'secure boot and restricted downloads|stop');
  assert.match((await look({flags:{SECURE_DOWNLOAD_ENABLE:true}})).stop,/locked/);
  for(const size of [null,'8MB','256KB','512KB'])assert.match((await look({size})).stop,/16 MB/);
  assert.equal((await look({size:'32MB'})).stop,'');

  r=await look({memory:1});assert.match(r.stop,/cannot start on this chip/);assert.equal(r.facts.Chip,'Looks like a T-Deck Plus|stop');
  assert.equal((await look({memory:2})).facts.Chip,'Not the one in a T-LoRa Pager|stop');
  r=await look({board:'deck',memory:0});assert.equal(r.stop,'');assert.match(r.warning,/does not look like a T-Deck Plus/);assert.equal(r.facts.Chip,'Looks like a T-LoRa Pager|warn');

  await assert.rejects(look({digest:'bb'}),/contradicting answers/);       // the bytes say equal, the checksum does not
  await assert.rejects(look({digest:'bb',table:current.subarray(0,64)}),/contradicting answers/);
  r=await look({digest:'bb',table:twoSlots,app:image('arduino-lib-builder','5.5')});
  assert.equal(r.erase,true);assert.equal(r.facts['Installed now'],'Another program|ok');assert.match(r.facts['Contacts and settings'],/divided differently\|warn/);
  assert.deepEqual(r.calls.at(-1),['read',0x20000,288]);
  r=await look({digest:'bb',table:twoSlots,app:Buffer.alloc(288,0xff)});assert.equal(r.facts['Installed now'],'Another program|ok');
  r=await look({digest:'bb',table:Buffer.alloc(3072,0xff),app:Buffer.alloc(288,0xff)});assert.equal(r.facts['Installed now'],'Nothing that can start|ok');assert.equal(r.erase,true);

  // From the layouts before to the one with two places: nothing is erased,
  // once the program is Meshable or was cut off, and only if one wants to keep it.
  for(const table of [single,larger]){
    const step={digest:'bb',table,boot:'bb'};
    r=await look(step);
    assert.deepEqual([r.stop,r.erase,r.facts['Contacts and settings'],r.facts.Memory],['',false,'Stay on the device|ok','Gets a second place for the program; nothing is erased|ok']);
    assert.deepEqual(r.calls,[['md5',0x8000,3072],['read',0x8000,3072],...READS,['read',0x10000,288],['md5',0,20000]]);
    assert.deepEqual(r.steps,[[2,0x310000],[0,0],[null,0x610000],[1,0x8000]]);assert.equal(r.old,'Meshable 0.1.248');  // the layout last
    r=await look({...step,app:nothing});assert.match(r.facts['Installed now'],/interrupted/);assert.equal(r.erase,false);assert.equal(r.old,'');assert.equal(r.steps.length,4);
    r=await look({...step,app:image('blink','1')});assert.equal(r.erase,true);assert.match(r.facts['Contacts and settings'],/another program/);assert.equal(r.facts.Memory,undefined);
    r=await look({...step,keep:false});assert.deepEqual([r.erase,r.steps,r.old,r.facts.Memory,r.facts['If the new version fails']],[true,[],'',undefined,undefined]);
    // Everything but the layout was written before the cable was pulled.
    r=await look({...step,rows:[entry(2,NEW),blank],second:image(ours,'0.1.249-pager')});
    assert.deepEqual(r.steps,[[2,0x310000],[0,0],[null,0x610000],[1,0x8000]]);assert.deepEqual(r.data[2].subarray(0,32),entry(4,NEW));
  }
  // The cable was pulled while the layout was written: nothing there, a part
  // of it, or all but its checksum. Our program tells whose data it is.
  const torn=n=>Buffer.concat([current.subarray(0,n),Buffer.alloc(3072-n,0xff)]), step={digest:'bb'};
  for(const n of [0,32,64,96,128,160]){
    r=await look({...step,table:torn(n),rows:[entry(2,NEW),blank]});assert.deepEqual([r.erase,r.old,r.steps.at(-1)],[false,'Meshable 0.1.248',[1,0x8000]],String(n));
    for(const app of [image('blink','1'),nothing])assert.equal((await look({...step,table:torn(n),app})).erase,true);
  }
  // Other layouts with the same beginning are not ours.
  const moved=Buffer.from(single);moved.writeUInt32LE(0x5000,8);
  for(const table of [moved,twoSlots,Buffer.concat([single.subarray(0,96),single.subarray(64,96),Buffer.alloc(2944,0xff)])]){
    r=await look({...step,table});assert.equal(r.erase,true);assert.ok(!r.calls.some(c=>c[1]>=0x610000));
  }

  r=await look({app:image(ours,'1')});assert.equal(r.facts['Installed now'],'Meshable before v0.1.249|ok');assert.equal(r.old,'Meshable from before v0.1.249');
  r=await look({app:nothing});assert.match(r.facts['Installed now'],/interrupted/);assert.equal(r.erase,false);assert.equal(r.facts['If the new version fails'],undefined);
  assert.equal((await look({app:image(ours,'0.1.249-pager')})).facts['Installed now'],'Meshable 0.1.249, this version|ok');
  r=await look({app:image('blink','1')});assert.equal(r.erase,true);assert.equal(r.facts['Installed now'],'Another program (blink)|ok');assert.match(r.facts['Contacts and settings'],/another program/);
  r=await look({app:image(ours,'0.1.248-deck')});assert.equal(r.facts['Installed now'],'Meshable 0.1.248 for the T-Deck Plus|warn');assert.equal(r.erase,false);
  r=await look({app:image(ours,'0.2.0-pager')});assert.match(r.warning,/older version/);assert.equal(r.facts['Installed now'],'Meshable 0.2.0|warn');
  r=await look({app:image(ours,'0.2.0-pager'),keep:false});assert.equal(r.warning,'');assert.equal(r.erase,true);assert.equal(r.facts['Contacts and settings'],'Erased, as you chose|warn');
  console.log('Device check: table and program formats, build plan, 15 records of what starts and '+looks+' device answers passed.');
})().catch(e=>{console.error(e);process.exitCode=1;});
