'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const query = {value:'', addEventListener(type, fn) {assert.equal(type,'input'); this.update=fn;}};
const root = {hidden:true}, count = {}, empty = {hidden:true};
const cards = ['Using your device keys sounds','Getting started simulator','Messaging unread inbox','Controls Saver and alerts','Storage contacts backup','Developer ESP-IDF SDK'].map(textContent=>({textContent, hidden:false}));
const ids = {'manual-search':root,'manual-query':query,'manual-results':count,'manual-empty':empty};
const script = fs.readFileSync(path.join(__dirname,'../app/static/manual.js'),'utf8');
vm.runInNewContext(script,{document:{getElementById:id=>ids[id],querySelectorAll:()=>cards}});
assert.equal(root.hidden,false);
for(const [value,n] of [['',6],['  INBOX ',1],['unread inbox',1],['backup',1],['SDK',1],['inbox backup',0],['<script>',0],['',6]]){
 query.value=value; query.update(); assert.equal(cards.filter(c=>!c.hidden).length,n); assert.equal(count.textContent,`${n} of 6 chapters`); assert.equal(empty.hidden,n!==0);
}
// A missing optional enhancement must leave the document usable.
vm.runInNewContext(script,{document:{getElementById:()=>null,querySelectorAll:()=>[]}});
console.log('Manual search: case, whitespace, multiword, no-match, hostile text, reset and missing nodes passed.');
