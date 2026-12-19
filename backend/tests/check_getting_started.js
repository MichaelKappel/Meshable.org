'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const script = fs.readFileSync(__dirname+'/../app/static/getting-started.js','utf8');
const handlers = {};
const listen = (event, fn) => { handlers[event] = fn; };
const options = ['general','pager','deck','sample'].map(value=>({value,dataset:{url:'/'+value}}));
const picker = {options, value:'general', addEventListener:listen};
let current = {dataset:{guide:'general'}}, navigated;
const panel = {
  setAttribute(){}, removeAttribute(){}, replaceChildren(node){current=node;},
  querySelector:()=>current, set textContent(text){current=null;}
};
const location = {hash:'',search:'',assign:url=>{navigated=url;},replace:url=>{navigated=url;}};
const pending = {};
const context = {
  window:{addEventListener:listen}, location, history:{pushState(){}}, URLSearchParams,
  document:{getElementById:id=>id==='guide-device'?picker:panel},
  fetch:url=>new Promise(resolve=>{pending[url]=()=>resolve({ok:true,text:async()=>url.slice(1)});}),
  DOMParser:class {parseFromString(guide){return {querySelector:()=>({dataset:{guide}})};}}
};
async function test(){
  vm.runInNewContext(script,context);
  assert.equal(picker.value,'general');
  picker.value='pager';const old=handlers.change();
  picker.value='sample';const last=handlers.change();
  pending['/sample']();await last;
  pending['/pager']();await old;
  assert.equal(current.dataset.guide,'sample');
  location.hash='#deck';handlers.popstate();pending['/deck']();
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(current.dataset.guide,'deck');
  location.hash='#unknown';handlers.popstate();pending['/general']();
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(current.dataset.guide,'general');
  context.document.getElementById=id=>id==='guide-device'?picker:null;
  picker.value='pager';
  vm.runInNewContext(script,context);
  picker.value='deck';await handlers.change();
  assert.equal(navigated,'/deck');
  assert.equal(picker.value,'pager');
  console.log('Shared picker, new variant, history, stale responses and installer switch passed');
}
test().catch(error=>{console.error(error);process.exitCode=1;});
