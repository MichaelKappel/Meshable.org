#pragma once
// The page a phone or a computer gets from the device (v0.1.258). It has to
// work without the internet, so everything it needs is in here; the browser
// asks /maps.json for the rest (share.hpp).
namespace meshable::map {

inline constexpr char share_page[] = R"page(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Maps on this Meshable device</title>
<style>:root{color-scheme:dark}body{margin:0;background:#0b1117;color:#e8f3ee;font:18px/1.5 system-ui,sans-serif}main{max-width:36rem;margin:auto;padding:1.2rem}h1{font-size:1.5rem}h2{font-size:1.2rem;margin-top:2rem}ul{list-style:none;padding:0}li{border:1px solid #2b3b45;border-radius:12px;padding:.8rem 1rem;margin:.6rem 0;display:flex;gap:1rem;align-items:center;justify-content:space-between}small,p.quiet{color:#a9bbb5}a.save,label.add{display:inline-block;background:#9ce8c5;color:#0b1117;font-weight:700;border-radius:10px;padding:.7rem 1.1rem;text-decoration:none;cursor:pointer}input{position:absolute;opacity:0;width:1px}input:focus-visible+span{outline:3px solid #ffd479}progress{width:100%;height:1rem;accent-color:#9ce8c5}#say{min-height:1.6rem}[hidden]{display:none!important}</style></head>
<body><main><h1>Maps on this device</h1><p class="quiet">You are connected to the device itself. Nothing goes over the internet.</p>
<ul id="maps"><li>Looking at the card...</li></ul>
<section id="adding" hidden><h2>Put a map on the card</h2><p>Choose a map file whose name ends in <b>.pmtiles</b>. Such maps are made on meshable.org/maps. A route somebody walked, <b>.gpx</b>, can go there, too.</p>
<label class="add"><input type="file" id="file" accept=".pmtiles,.gpx"><span>Choose a map</span></label></section>
<progress id="bar" max="1" value="0" hidden></progress><p id="say" role="status"></p>
<script>
const at=id=>document.getElementById(id),mb=n=>(n/1048576).toFixed(n<10485760?1:0)+' MB';
let known=[];
async function look(){try{const j=await(await fetch('/maps.json')).json();known=j.maps;at('adding').hidden=!j.add;
at('maps').replaceChildren(...(known.length?known.map((m,i)=>{const li=document.createElement('li'),t=document.createElement('span'),s=document.createElement('small'),a=document.createElement('a');
t.append(m.name,document.createElement('br'),s);s.textContent=mb(m.bytes);a.className='save';a.textContent='Save';const e=/\.gpx$/i.test(m.name)?'':'.pmtiles';a.href='/map/'+i+'/'+encodeURIComponent(m.name)+e;a.download=m.name+e;li.append(t,a);return li}):[Object.assign(document.createElement('li'),{textContent:'No map on the card yet.'})]))}
catch{at('say').textContent='The device does not answer. Is this phone or computer still in its Wi-Fi?'}}
at('file').onchange=()=>{const f=at('file').files[0];if(!f)return;const n=f.name.replace(/\.pmtiles$/i,'');at('file').value='';
if(!/\.(pmtiles|gpx)$/i.test(f.name))return at('say').textContent='That is neither a map (.pmtiles) nor a route (.gpx).';
if(known.some(m=>m.name.toLowerCase()===n.toLowerCase()&&m.bytes===f.size))return at('say').textContent='This map is on the card already.';
const x=new XMLHttpRequest,bar=at('bar'),began=Date.now();bar.hidden=false;bar.value=0;at('adding').hidden=true;
const end=t=>{bar.hidden=true;at('say').textContent=t;look()};
x.upload.onprogress=e=>{bar.value=e.loaded/e.total;const s=(Date.now()-began)/1000,left=s/e.loaded*(e.total-e.loaded);at('say').textContent=mb(e.loaded)+' of '+mb(e.total)+(s>3?', about '+(left<90?Math.ceil(left)+' s':Math.ceil(left/60)+' min')+' left':'')};
x.onload=()=>end(x.status===201?n+' is on the card.':x.responseText||'The device did not take it.');x.onerror=()=>end('The connection broke. Stay close to the device and try again.');
x.open('PUT','/new/'+encodeURIComponent(f.name));x.send(f)};
look();
</script></main></body></html>
)page";

}  // namespace meshable::map
