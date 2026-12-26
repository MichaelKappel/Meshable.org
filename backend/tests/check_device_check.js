// device-check.js against the binary layouts it reads and every answer a chip can give.
const assert=require('node:assert/strict'), vm=require('node:vm'), fs=require('node:fs');
const window={};
vm.runInNewContext(fs.readFileSync(__dirname+'/../app/static/device-check.js','utf8'),{window});
const {plan,inspect,partitions,program,newer,name}=window.deviceCheck;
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

// The build against itself.
const version='0.1.249';
const files=(app=image(ours,version+'-pager'),table=single)=>[{data:Buffer.from('boot')},{data:table},{data:app}];
const parts=(change={})=>[0,0x8000,0x10000].map((offset,i)=>({offset,bytes:[20000,3072,800000][i],md5:'aa',...change[i]}));
assert.deepEqual(plain(plan('pager',version,parts(),files()).saved),{type:1,kind:2,offset:0x9000,bytes:0x6000,name:'nvs'});
for(const [words,p,f,board='pager'] of [
  [/no place for saved data/,parts(),files(undefined,twoSlots)],
  [/no place for saved data/,parts(),files(undefined,Buffer.alloc(3072,0xff))],
  [/overwrite saved data/,parts({1:{bytes:4097}}),files()],
  [/overwrite saved data/,parts({0:{offset:0xe000,bytes:1}}),files()],
  [/does not fit/,parts({2:{bytes:0x100001}}),files()],
  [/does not fit/,parts({2:{offset:0x20000}}),files()],
  [/not Meshable 0.1.249 for the T-Deck Plus/,parts(),files(),'deck'],
  [/not Meshable/,parts(),files(image(ours,'0.1.248-pager'))],
  [/not Meshable/,parts(),files(image(ours,'1'))],
  [/not Meshable/,parts(),files(image('blink','0.1.249-pager'))]])assert.throws(()=>plan(board,version,p,f),words);
assert.equal(name('deck'),'T-Deck Plus');

// The device. `calls` proves that nothing but reads is ever asked for.
async function look({board='pager',keep=true,crypt=0,flags={},restricted=false,size='16MB',memory=board==='deck'?1:0,digest='AA',table=single,app=image(ours,'0.1.248-'+board)}={}){
  const calls=[];
  const loader={secureDownloadMode:restricted,async getSecurityInfo(){return {flashCryptCnt:crypt,parsedFlags:flags};},
    async detectFlashSize(){return size;},chip:{async getPsramCap(){return memory;}},
    async flashMd5sum(at,n){calls.push(['md5',at,n]);return digest;},
    async readFlash(at,n){calls.push(['read',at,n]);return at===0x8000?table.subarray(0,n):app.subarray(0,n);}};
  const found=await inspect(new Proxy(loader,{get(t,k){assert.ok(k in t,'asked for '+String(k));return t[k];}}),{board,version,parts:parts(),files:files(),keep});
  const facts=Object.fromEntries(found.facts.map(f=>[f.name,f.value+'|'+f.style]));
  return {...found,facts,calls:plain(calls)};
}
(async()=>{
  let r=await look();
  assert.deepEqual([r.stop,r.erase,r.warning],['',false,'']);
  assert.deepEqual(r.facts,{'Chip lock':'None|ok','Flash memory':'16 MB|ok','Chip':'Right for the T-LoRa Pager|ok','Installed now':'Meshable 0.1.248|ok','Contacts and settings':'Stay on the device|ok'});
  // Equal by the chip's checksum: the table is not read, saved data never is.
  assert.deepEqual(r.calls,[['md5',0x8000,3072],['read',0x10000,288]]);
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
  await assert.rejects(look({digest:'bb',table:single.subarray(0,64)}),/contradicting answers/);
  r=await look({digest:'bb',table:twoSlots,app:image('arduino-lib-builder','5.5')});
  assert.equal(r.erase,true);assert.equal(r.facts['Installed now'],'Another program|ok');assert.match(r.facts['Contacts and settings'],/divided differently\|warn/);
  assert.deepEqual(r.calls.at(-1),['read',0x20000,288]);
  r=await look({digest:'bb',table:twoSlots,app:Buffer.alloc(288,0xff)});assert.equal(r.facts['Installed now'],'Another program|ok');
  r=await look({digest:'bb',table:Buffer.alloc(3072,0xff)});assert.equal(r.facts['Installed now'],'Nothing that can start|ok');assert.equal(r.erase,true);

  assert.equal((await look({app:image(ours,'1')})).facts['Installed now'],'Meshable before v0.1.249|ok');
  r=await look({app:Buffer.alloc(288,0xff)});assert.match(r.facts['Installed now'],/interrupted/);assert.equal(r.erase,false);
  assert.equal((await look({app:image(ours,'0.1.249-pager')})).facts['Installed now'],'Meshable 0.1.249, this version|ok');
  r=await look({app:image('blink','1')});assert.equal(r.erase,true);assert.equal(r.facts['Installed now'],'Another program (blink)|ok');assert.match(r.facts['Contacts and settings'],/another program/);
  r=await look({app:image(ours,'0.1.248-deck')});assert.equal(r.facts['Installed now'],'Meshable 0.1.248 for the T-Deck Plus|warn');assert.equal(r.erase,false);
  r=await look({app:image(ours,'0.2.0-pager')});assert.match(r.warning,/older version/);assert.equal(r.facts['Installed now'],'Meshable 0.2.0|warn');
  r=await look({app:image(ours,'0.2.0-pager'),keep:false});assert.equal(r.warning,'');assert.equal(r.erase,true);assert.equal(r.facts['Contacts and settings'],'Erased, as you chose|warn');
  console.log('Device check: table and program formats, build plan and 30 device answers passed.');
})().catch(e=>{console.error(e);process.exitCode=1;});
