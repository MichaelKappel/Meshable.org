'use strict';
const assert=require('assert');
const fs=require('fs');
const vm=require('vm');
const path=require('path');
const source=fs.readFileSync(path.join(__dirname,'../app/static/admin.js'),'utf8');
(async()=>{
  for(const [success,legacy] of [[true,false],[true,true],[false,false]]){
    let click, count=0;
    const check={disabled:false,addEventListener(type,handler){assert.equal(type,'click');click=handler;}};
    const status={textContent:''}, report={textContent:''};
    const elements={'build-host-check':check,'build-host-status':status,'build-host-report':report,'candidate-controls':{hidden:true}};
    vm.runInNewContext(source,{document:{getElementById(id){return elements[id];}},fetch:async(url,options)=>{
      count++; assert(check.disabled);assert.equal(url,'/admin/api/build-host');assert.equal(options.method,'POST');assert.equal(options.credentials,'same-origin');assert.equal(options.headers['X-Meshable-Admin'],'build-host-v1');assert.equal(options.body,'check');
      return {ok:success,status:success?200:503,json:async()=>({tool_executable_observations:{cmake:{state:'version_observed',version:'3.30.5',requirements_range_matches:true},ninja:{state:'version_observed',version:'1.13.2.git.kitware.jobserver-pipe-1',requirements_range_matches:true}},containment_observations:legacy?{state:"membership_observed",membership_kind:"v1"}:{state:"observed",membership_kind:"v2",mount_read_only:true},private_job_ledger:{state:"not_initialized"},attached_panel_probe:{state:"observed",build_authorized:false},build_authorized:false,flashing_enabled:false})};
    }});
    await click(); assert.equal(count,1);assert(!check.disabled);
    if(success){assert(status.textContent.includes('cmake: 3.30.5 (range matches)'));assert(status.textContent.includes('ninja: 1.13.2.git.kitware.jobserver-pipe-1 (range matches)'));assert(status.textContent.includes('Private job ledger: not_initialized'));assert(status.textContent.includes(legacy?'Containment: membership_observed [v1]':'Containment: observed [v2] (read-only mount)'));assert(status.textContent.includes('Attached panel probe: observed'));assert(status.textContent.includes('Build and flashing remain locked'));assert.equal(JSON.parse(report.textContent).build_authorized,false);}
    else{assert(status.textContent.includes('503'));assert.equal(report.textContent,'');}
  }
  // Saved status is refreshed with read-only GET; no automatic invocation.
  let refresh,poll,visibility,count=0,fail=false;
  const button={disabled:false,addEventListener(type,handler){assert.equal(type,'click');refresh=handler;}};
  const elements={'build-host-check':{addEventListener(){}},'candidate-controls':{hidden:true},'hosted-native-refresh':button};
  for(const id of ['hosted-native-status','hosted-native-report','native-setup','native-build','native-current-build','native-inspection','native-inspection-detail','native-candidate-review','native-operation-lock','native-next','native-entry'])elements[id]={textContent:''};
  const doc={hidden:false,getElementById(id){return elements[id];},addEventListener(type,handler){assert.equal(type,'visibilitychange');visibility=handler;}};
  vm.runInNewContext(source,{document:doc,setInterval(handler,ms){assert.equal(ms,15000);poll=handler;},fetch:async(url,options)=>{
    assert.equal(url,'/admin/api/hosted-native-status');assert.equal(options.method,'GET');assert.equal(options.cache,'no-store');count++;
    return {ok:!fail,status:fail?403:200,json:async()=>({setup:{state:'recovery_required',stage:'sdk-install',exit_code:1},build:{state:'not_started'},current_build:{state:'active',stage:'first'},operation_lock:'free_at_observation',inspection:{state:'failed',inspection_step:'nm-symbols',reason_hint:'Selected tool failed'},next_entry:count===1?'run_sdk_recovery.py':'unapproved.py',next_action:'Preserve evidence.'})};
  }});
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(count,1);assert(elements['native-entry'].textContent.includes('run_sdk_recovery.py'));assert(elements['native-current-build'].textContent.includes('Foreground lock held — first'));assert(elements['native-setup'].textContent.includes('Recovery required'));assert(elements['native-inspection-detail'].textContent.includes('nm-symbols'));assert(elements['native-operation-lock'].textContent.includes('Free at observation'));
  await refresh();assert.equal(count,2);assert.equal(elements['native-entry'].textContent,'');
  doc.hidden=true;poll();assert.equal(count,2);doc.hidden=false;visibility();await new Promise(resolve=>setImmediate(resolve));assert.equal(count,3);
  poll();await new Promise(resolve=>setImmediate(resolve));assert.equal(count,4);
  fail=true;await refresh();assert(elements['hosted-native-status'].textContent.includes('403'));assert.equal(elements['hosted-native-report'].textContent,'');assert.equal(elements['native-inspection-detail'].textContent,'');assert.equal(elements['native-inspection'].textContent,'Unknown');assert.equal(elements['native-current-build'].textContent,'Unknown');
  console.log('admin compatibility and saved console refresh contracts passed');
})().catch(e=>{console.error(e);process.exitCode=1;});
