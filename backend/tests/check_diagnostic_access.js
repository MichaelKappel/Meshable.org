'use strict';
const assert = require('assert');
const fs = require('fs');
const vm = require('vm');
const path = require('path');
const source = fs.readFileSync(path.join(__dirname,'../app/static/diagnostic-access.js'),'utf8');
(async()=>{
  for (const hash of ['#token='+'a'.repeat(64),'#token=bad','']) {
    let clean=false, calls=0;
    const status={textContent:''}, report={textContent:''};
    const window={location:{hash},history:{replaceState(a,b,p){assert.equal(p,'/admin/access');clean=true;}}};
    await vm.runInNewContext(source,{window,document:{getElementById(id){return id==='diagnostic-access-status'?status:report;}},fetch:async(url,options)=>{assert(clean);calls++;assert.equal(url,'/admin/access');assert.equal(options.body,'a'.repeat(64));assert.equal(options.method,'POST');assert.equal(options.credentials,'omit');assert.equal(options.headers['X-Meshable-Admin'],'diagnostic-access-v1');return {ok:true,json:async()=>({all_local_checks_pass:true})};}});
    assert(clean);assert.equal(calls,hash.length===71?1:0);if(calls) assert.equal(JSON.parse(report.textContent).all_local_checks_pass,true);
  }
  console.log('diagnostic access browser-script contract passed');
})().catch(e=>{console.error(e);process.exitCode=1;});
