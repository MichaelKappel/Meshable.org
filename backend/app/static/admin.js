'use strict';
(() => {
  const hostCheck=document.getElementById('build-host-check'), hostStatus=document.getElementById('build-host-status'), hostReport=document.getElementById('build-host-report');
  hostCheck.addEventListener('click',async()=>{
    if(hostCheck.disabled)return;
    hostCheck.disabled=true;hostReport.textContent='';hostStatus.textContent='Testing this hosting environment…';
    try{
      const r=await fetch('/admin/api/build-host',{method:'POST',credentials:'same-origin',cache:'no-store',headers:{'Content-Type':'application/octet-stream','X-Meshable-Admin':'build-host-v1'},body:'check'});
      if(!r.ok)throw Error('Hosting test unavailable ('+r.status+'). Verify deployment and owner access.');
      const data=await r.json();
      hostReport.textContent=JSON.stringify(data,null,2);
      const tools=data.tool_executable_observations||{};
      const summary=['cmake','ninja'].map(name=>{const t=tools[name];return name+': '+(t&&t.state==='version_observed'&&typeof t.version==='string'?t.version+(t.requirements_range_matches?' (range matches)':' (outside required range)'):(t&&t.state)||'not attempted');}).join('; ');
      const ledger=data.private_job_ledger;
      const states=['not_initialized','empty','queued','claimed','preflight','compiling-first','compiling-second','comparing','candidate-review-pending','failed','cancelled','interrupted','source_mismatch','unavailable','protection_unverified'];
      const stage=ledger&&states.includes(ledger.state)?ledger.state:'not observed';
      const containment=data.containment_observations;
      const containmentStates=['observed','membership_observed','not_detected','mapping_unverified','membership_changed','unavailable','unsupported','not_attempted'];
      const containmentStatus=containment&&containmentStates.includes(containment.state)?containment.state:'not observed';
      const membership=containment&&['v1','v2','hybrid'].includes(containment.membership_kind)?' ['+containment.membership_kind+']':'';
      const containmentHint=containmentStatus==='observed'?(containment.mount_read_only?' (read-only mount)':' (delegation unverified)'):'';
      const attached=data.attached_panel_probe;
      const attachedStates=['not_initialized','started','observed','failed','timed_out','output_limit','interrupted','identity_changed','exit_unconfirmed','source_mismatch','unavailable','protection_unverified'];
      const attachedStage=attached&&attachedStates.includes(attached.state)?attached.state:'not observed';
      hostStatus.textContent='Observations returned. '+summary+'. Private job ledger: '+stage+'. Containment: '+containmentStatus+membership+containmentHint+'. Attached panel probe: '+attachedStage+'. Build and flashing remain locked.';
    }catch(e){hostStatus.textContent=e.message;}finally{hostCheck.disabled=false;}
  });
  const nativeRefresh=document.getElementById('hosted-native-refresh');
  if(nativeRefresh){
    const label=document.getElementById('hosted-native-status'), report=document.getElementById('hosted-native-report');
    const inspection=document.getElementById('native-inspection'), detail=document.getElementById('native-inspection-detail'), review=document.getElementById('native-candidate-review'), lock=document.getElementById('native-operation-lock');
    const releaseReadiness=document.getElementById('native-release-readiness');
    const prior192=document.getElementById('native-prior-v192'), current=document.getElementById('native-current-build'), sourceUpdate=document.getElementById('native-source-update');
    const setup=document.getElementById('native-setup'), build=document.getElementById('native-build'), next=document.getElementById('native-next'), entry=document.getElementById('native-entry');
    const entries=['run_sdk_setup.py','run_sdk_recovery.py','run_firmware_build.py','run_firmware_build.py recover-build','run_inspection_recovery.py','run_inspection_recovery.py review','run_firmware_build.py build-v193'];
    const states={'not_started':'Not started','recovery_required':'Recovery required','prior_setup_verified':'Prior setup receipt accepted; fresh SDK checks required','prior_repeat_recorded':'Two prior compile receipts recorded; inspection separate','setup-complete':'Setup receipt observed','candidate-review-pending':'Candidate review pending','active':'Foreground lock held','interrupted':'Interrupted or abandoned','failed':'Failed','source_mismatch':'Different source revision','unavailable':'Unavailable'};
    const describe=row=>row&&Object.hasOwn(states,row.state)?states[row.state]+(row.stage?' — '+row.stage:'')+(Number.isInteger(row.exit_code)?' (exit '+row.exit_code+')':''):'Unknown';
    async function nativeStatus(){
      if(nativeRefresh.disabled)return;
      nativeRefresh.disabled=true;label.textContent='Reading saved foreground status…';
      report.textContent='';setup.textContent=build.textContent='Unknown';next.textContent='No operation selected.';entry.textContent='';
      if(sourceUpdate)sourceUpdate.textContent='Unknown';if(prior192)prior192.textContent='Unknown';if(current)current.textContent='Unknown';if(inspection)inspection.textContent='Unknown';if(detail)detail.textContent='';if(review)review.textContent='';if(lock)lock.textContent='Unknown';
      try{
        const r=await fetch('/admin/api/hosted-native-status',{method:'GET',credentials:'same-origin',cache:'no-store'});
        if(!r.ok)throw Error('Native status unavailable ('+r.status+'). Owner session required.');
        const data=await r.json();report.textContent=JSON.stringify(data,null,2);
        if(releaseReadiness){
          const state=data.current_build?.state;
          releaseReadiness.textContent=data.experimental_available===true?'Available automatically — return to the installer.':
            data.source_update?.state==='pending_owner_review'?'Source update pending — use the indicated recovery operation first.':
            data.operation_lock==='held'||state==='active'?'A foreground operation is active. Wait for the saved terminal result.':
            state==='failed'||state==='interrupted'?'Build did not complete. Inspect the saved stage and next owner action; preserve the failure.':
            state==='source_mismatch'?'Saved build belongs to a different source revision. Verify deployment identity.':
            state==='candidate-review-pending'?'A compile candidate exists, but no eligible experimental runtime is available. Inspect the saved result; do not replay it.':
            state==='not_started'?'Current firmware has not been built. Open the installer to request it automatically.':
            'No eligible firmware is available. Check the saved status and next owner action below.';
        }
        setup.textContent=describe(data.setup);build.textContent=describe(data.build);
        if(sourceUpdate)sourceUpdate.textContent=({'pending_owner_review':'Pending owner review — builds inhibited','not_observed':'No pending transaction observed'})[data.source_update?.state]||'Unknown';
        if(prior192)prior192.textContent=data.prior_build_v192?describe(data.prior_build_v192):'No prior v192 build recorded';
        if(current)current.textContent=(typeof data.project_version==='string'?data.project_version+' — ':'')+(data.current_build?describe(data.current_build):'No new revision build recorded');
        if(inspection)inspection.textContent=data.inspection?describe(data.inspection):'No separate inspection recovery recorded';
        if(lock)lock.textContent=({'held':'Held — do not start another operation','free_at_observation':'Free at observation (not proof all descendants exited)','not_observed':'Not observed'})[data.operation_lock]||'Unknown';
        const i=data.inspection||{};
        if(detail)detail.textContent=[i.inspection_step?'Last recorded substep: '+i.inspection_step:'',i.reason_hint||'',i.terminal_recorded_at_utc?'Terminal record: '+i.terminal_recorded_at_utc:''].filter(Boolean).join(' · ');
        if(review&&i.candidate_review)review.textContent=JSON.stringify(i.candidate_review,null,2);
        next.textContent=data.next_action||'No operation recommended. Preserve evidence.';
        if(data.next_entry==='run_firmware_build.py')entry.textContent='Open the installer for automatic build. Hosting panel fallback: run_verify_site.py.';
        else if(entries.includes(data.next_entry))entry.textContent='Execute Python Script: '+data.next_entry+(data.next_entry.includes(' ')?'':' (no arguments)');
        label.textContent=data.experimental_available?'Saved status refreshed. Experimental firmware automatically available at /install.':'Saved status refreshed. No build launched. Flashing remains locked.';
      }catch(e){if(releaseReadiness)releaseReadiness.textContent='Build status unavailable. Verify owner access and deployment, then refresh status.';label.textContent=e.message+' Saved outcome not confirmed; do not replay.';if(sourceUpdate)sourceUpdate.textContent='Unknown';if(prior192)prior192.textContent='Unknown';if(current)current.textContent='Unknown';if(inspection)inspection.textContent='Unknown';if(detail)detail.textContent='';if(review)review.textContent='';if(lock)lock.textContent='Unknown';report.textContent='';entry.textContent='';}finally{nativeRefresh.disabled=false;}
    }
    nativeRefresh.addEventListener('click',nativeStatus);nativeStatus();
    // Read-only polling; a hidden tab does not create or resume an operation.
    setInterval(()=>{if(!document.hidden)nativeStatus();},15000);
    document.addEventListener('visibilitychange',()=>{if(!document.hidden)nativeStatus();});
  }
  const candidateControls=document.getElementById('candidate-controls');
  if (!candidateControls || candidateControls.hidden) return;
  const plan=document.getElementById('admin-plan'), bins=document.getElementById('admin-bins'), upload=document.getElementById('admin-upload'), status=document.getElementById('admin-status'), list=document.getElementById('admin-list');
  const reviewFile=document.getElementById('review-file'), reviewUpload=document.getElementById('review-upload'), reviewStatus=document.getElementById('review-status'), reviewDetails=document.getElementById('review-details');
  let busy=false, selected=null, revision=0, reviewing=false;
  const reviewReady=()=>{reviewUpload.disabled=reviewing||!selected||reviewFile.disabled||reviewFile.files.length!==1;};
  async function inspect(name){
    const rev=++revision; selected=null;reviewFile.disabled=true;reviewFile.value='';reviewReady();reviewDetails.textContent='';reviewStatus.textContent='Revalidating exact candidate…';
    try{
      const r=await fetch('/admin/api/candidate/'+name,{credentials:'same-origin',cache:'no-store'});
      if(!r.ok)throw Error('Stored bundle invalid or unavailable ('+r.status+').');
      const d=await r.json();if(rev!==revision)return;
      reviewStatus.textContent=d.review_status==='signature_valid'?'Signature valid — compile-only, NOT approved for flashing':d.review_status==='invalid_or_unavailable'?'Review invalid or verifier unavailable — NOT approved':'No valid signed review — NOT approved';
      reviewDetails.textContent=JSON.stringify(d,null,2);selected=name;reviewFile.disabled=!d.review_key_sha256||d.review_status!=='unsigned';reviewReady();
    }catch(e){if(rev===revision)reviewStatus.textContent=e.message;}
  }
  reviewFile.addEventListener('change',reviewReady);
  reviewUpload.addEventListener('click',async()=>{
    if(reviewing||!selected)return;const name=selected,rev=revision,f=reviewFile.files[0];if(!f||!f.size||f.size>8192){reviewStatus.textContent='Review file must be 1–8192 bytes.';return;}
    reviewing=true;reviewReady();
    try{const r=await fetch('/admin/api/candidate/'+name,{method:'POST',credentials:'same-origin',headers:{'Content-Type':'application/octet-stream','X-Meshable-Admin':'review-v1'},body:f});if(!r.ok)throw Error('Review rejected ('+r.status+').');if(rev===revision)await inspect(name);}
    catch(e){if(rev===revision)reviewStatus.textContent=e.message;}finally{reviewing=false;reviewReady();}
  });
  const bundle=document.getElementById('bundle-file'),bundleUpload=document.getElementById('bundle-upload'),bundleStatus=document.getElementById('bundle-status');
  const ready=()=>{upload.disabled=busy||plan.files.length!==1||bins.files.length!==3;bundleUpload.disabled=busy||bundle.files.length!==1;};
  bundle.addEventListener('change',ready);
  bundleUpload.addEventListener('click',async()=>{
    if(busy)return;const f=bundle.files[0];if(!f||!f.size||f.size>16908288){bundleStatus.textContent='Choose a bounded candidate ZIP.';return;}
    busy=true;ready();bundleStatus.textContent='Validating exact ZIP…';
    try{const r=await fetch('/admin/api/bundles',{method:'POST',credentials:'same-origin',headers:{'Content-Type':'application/octet-stream','X-Meshable-Admin':'bundle-v1'},body:f});if(!r.ok)throw Error('Server rejected ZIP ('+r.status+').');const d=await r.json();bundleStatus.textContent='Stored exact candidate SHA-256: '+d.sha256+' — not approved for flashing.';await refresh();await inspect(d.candidate);}
    catch(e){bundleStatus.textContent=e.message;}finally{busy=false;ready();}
  });
  plan.addEventListener('change',ready);bins.addEventListener('change',ready);
  async function refresh(){
    try{
      const r=await fetch('/admin/api/candidates',{credentials:'same-origin',cache:'no-store'});if(!r.ok)throw Error('List unavailable');
      const result=await r.json();list.replaceChildren();
      for(const name of result.candidates){if(!/^candidate-[a-f0-9]{32}\.zip$/.test(name))continue;const li=document.createElement('li'),a=document.createElement('a');a.href='/admin/download/'+name;a.textContent=name;const b=document.createElement('button');b.type='button';b.textContent='Inspect';b.addEventListener('click',()=>inspect(name));li.append(a,b);list.append(li);}
    }catch(e){list.textContent='Could not load private candidates.';}
  }
  upload.addEventListener('click',async()=>{
    if(busy)return;busy=true;ready();status.textContent='Checking and uploading private candidate…';
    try{
      const p=plan.files[0], files=Array.from(bins.files);if(!p||p.size>65536||files.length!==3)throw Error('Select valid plan and three files.');
      const ordered=['bootloader.bin','partition-table.bin','meshable_native_probe.bin'].map(name=>files.find(f=>f.name===name));
      if(ordered.some(f=>!f)||ordered.reduce((n,f)=>n+f.size,0)>16777216)throw Error('Wrong file names or size limit exceeded.');
      const prefix=new Uint8Array(4);new DataView(prefix.buffer).setUint32(0,p.size);
      const r=await fetch('/admin/api/candidates',{method:'POST',credentials:'same-origin',headers:{'Content-Type':'application/octet-stream','X-Meshable-Admin':'candidate-v1'},body:new Blob([prefix,p,...ordered])});
      if(!r.ok)throw Error('Server rejected the candidate ('+r.status+'). Check the private plan, hashes and storage capacity.');
      status.textContent='Validated and stored privately. Not approved for flashing.';await refresh();
    }catch(e){status.textContent=e.message;}finally{busy=false;ready();}
  });
  document.getElementById('admin-refresh').addEventListener('click',refresh);ready();refresh();
})();

// Private-file owner sessions are revoked on the server, not just in the browser.
const ownerLogout = document.getElementById('owner-logout');
if (ownerLogout) ownerLogout.addEventListener('click', async () => {
  ownerLogout.disabled = true;
  try {
    const response = await fetch('/admin/logout', {method:'POST', headers:{'X-Meshable-Admin':'logout-v1'}, credentials:'same-origin'});
    if (response.ok) { window.location.assign('/admin/setup'); return; }
  } catch (_) { /* Do not claim logout if request failed. */ }
  ownerLogout.disabled = false;
  ownerLogout.textContent = 'Sign-out not confirmed — retry';
});
