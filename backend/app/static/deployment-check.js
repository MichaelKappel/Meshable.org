'use strict';
// Local transport checksum and identity comparisons. No installation or upload.
const DeploymentCheck = (() => {
  const limit = 131072;
  const hex = /^[a-f0-9]{64}$/;
  const version = /^(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})$/;
  const fixed = ['.htaccess','DEPLOY.md','START-HERE.md','passenger_wsgi.py','requirements.txt','review_candidate.py','run.py','setup_admin.py','setup_diagnostics.py','verify_deployment.py','source_bootstrap.py','run_attached_probe.py','run_hosted_native.py'];
  const panelEntries = ['run_sdk_setup.py', 'run_sdk_recovery.py', 'run_firmware_build.py', 'run_verify_site.py'];
  const inspectionEntries = ['run_inspection_recovery.py'];
  const brandAssets = ['app/static/esptool-js-licenses.txt','app/static/meshable-logo.png','app/static/favicon-16.png','app/static/favicon-32.png','app/static/meshable-hero.webp',...['pager-welcome','pager-contacts','pager-chat','pager-pairing','pager-network','pager-passed-on','pager-unreadable','pager-code','pager-sound','pager-private','pager-invite','pager-device-tools','deck-contacts','deck-network','deck-chat','deck-sound','deck-join','deck-code','deck-private-chat','pager-way','deck-way','pager-channel','deck-channel-invitation','deck-kept','pager-delete','pager-time','pager-time-zone','deck-days','pager-check','pager-check-keys','deck-check-touch','pager-places','pager-sharing','deck-person','pager-map','deck-map','deck-places','pager-point','pager-map-giving','pager-maps','deck-map-coming','pager-map-continent','pager-map-missing','deck-streets','pager-streets','deck-streets-coming','pager-route','deck-route-back','pager-route-map','deck-route-astray','pager-map-asked','deck-map-for-them'].map(n=>'app/static/screen-'+n+'.png')];
  const required = [...fixed.filter(name=>name!=='source_bootstrap.py'&&name!=='run_attached_probe.py'&&name!=='run_hosted_native.py'),'app/interfaces/http.py'];
  function object(v) { return v !== null && typeof v === 'object' && !Array.isArray(v); }
  function keys(v, names) { return object(v) && Object.keys(v).sort().join('|') === names.slice().sort().join('|'); }
  function parse(text) {
    if (typeof text !== 'string' || !text.trim() || text.length > limit) throw new Error('Enter nonempty JSON within 128 Ki characters.');
    try { return JSON.parse(text); } catch (_) { throw new Error('Invalid JSON. Copy the complete identity document, not the ZIP or page HTML.'); }
  }
  function validVersion(v) { return typeof v === 'string' && version.test(v); }
  function validHash(v) { return typeof v === 'string' && hex.test(v); }
  async function inspect(expectedText, observedText, digest) {
    const expected = parse(expectedText);
    if (!keys(expected,['schema','project_version','build_id','files']) || expected.schema !== 1 || !validVersion(expected.project_version) || !validHash(expected.build_id) || !object(expected.files)) throw new Error('Expected input must be a schema 1 DEPLOYMENT-ID.txt manifest.');
    const names = Object.keys(expected.files).sort();
    const [major,minor,patch] = expected.project_version.split('.').map(Number);
    const requiresBootstrap = major > 0 || minor > 1 || (minor === 1 && patch >= 160);
    const requiresAttached = major > 0 || minor > 1 || (minor === 1 && patch >= 180);
    const requiresHosted = major > 0 || minor > 1 || (minor === 1 && patch >= 182);
    const requiresPanel = major > 0 || minor > 1 || (minor === 1 && patch >= 185);
    const requiresInspection = major > 0 || minor > 1 || (minor === 1 && patch >= 187);
    if (requiresInspection && !inspectionEntries.every(name => Object.hasOwn(expected.files,name))) throw new Error('Expected manifest file inventory is incomplete for inspection recovery.');
    if (requiresPanel && !panelEntries.every(name => Object.hasOwn(expected.files,name))) throw new Error('Expected manifest file inventory is incomplete for panel entries.');
    if ((requiresHosted && !Object.hasOwn(expected.files,'run_hosted_native.py')) || (requiresAttached && !Object.hasOwn(expected.files,'run_attached_probe.py')) || names.length > 512 || !required.every(name => Object.hasOwn(expected.files,name)) || (requiresBootstrap && !Object.hasOwn(expected.files,'source_bootstrap.py'))) throw new Error('Expected manifest file inventory is incomplete or too large.');
    for (const name of names) {
      const safe = name.length <= 240 && (fixed.includes(name) || panelEntries.includes(name) || inspectionEntries.includes(name) || brandAssets.includes(name) || /^app\/(?:[A-Za-z0-9_-]+\/)*[A-Za-z0-9_-]+\.(py|html|css|js)$/.test(name));
      if (!safe || !validHash(expected.files[name])) throw new Error('Expected manifest contains an invalid path or hash.');
    }
    // ASCII path allowlist makes Python sort_keys compact serialization byte-identical.
    const canonical = '{'+names.map(name=>JSON.stringify(name)+':'+JSON.stringify(expected.files[name])).join(',')+'}';
    if (await digest(canonical) !== expected.build_id) throw new Error('Expected manifest fingerprint does not match its declared inventory. Use the unchanged extracted ZIP.');
    const observed = parse(observedText);
    if (!keys(observed,['project_version','build_id','package_match']) || !validVersion(observed.project_version) || typeof observed.package_match !== 'boolean' || !(validHash(observed.build_id) || (observed.build_id === 'unavailable' && !observed.package_match))) throw new Error('Observed input must be the public /api/v1/deployment JSON.');
    let code;
    if (!observed.package_match) code = 'mixed';
    else if (observed.project_version !== expected.project_version) code = 'version';
    else if (observed.build_id !== expected.build_id) code = 'build';
    else code = 'match';
    return {code, expectedVersion:expected.project_version, expectedBuild:expected.build_id, observedVersion:observed.project_version, observedBuild:observed.build_id, packageMatch:observed.package_match, count:names.length};
  }
  const messages = {
    mixed:['Running application reports an inconsistent package.', 'Stop and inspect the configured WSGI directory. Restore the previous known-good app if necessary. Deploy a complete matching tree, preserve private settings, and restart. Never regenerate the manifest to conceal mixed files.'],
    version:['Project versions differ.', 'Check the ZIP selected for deployment, the domain mapping, the application restart and managed caches. Uploading a ZIP alone does not change the running process.'],
    build:['Same version, different website fingerprint.', 'Check for partial uploads, old assets, local modifications or a different build with the same version. Replace the full public application tree after backup; preserve private settings.'],
    match:['The reported identities agree.', 'This is not proof of the actual files or every HTTP response. Run the Python verifier from the unchanged extracted website ZIP to compare exact pages, assets, APIs and installer lock.']
  };
  // Match actual archive bytes rather than downloaded filenames (browser renames are common).
  const archiveLimit = 64 * 1024 * 1024;
  const checksumLimit = 16384;
  const releaseName = /^Meshable-v((?:0|[1-9][0-9]{0,8})\.(?:0|[1-9][0-9]{0,8})\.(?:0|[1-9][0-9]{0,8}))-(Part-([12])-of-2\.zip|Combined-File-Manifest\.tsv|Suggested-Next-Prompt\.md|Verification\.md|Deploy\.py)$/;
  function parseChecksums(text) {
    if (typeof text !== 'string' || !text.trim() || text.length > checksumLimit) throw new Error('Select a nonempty release SHA256SUMS file (16 KiB maximum).');
    const full = /^([a-f0-9]{64}) [ *]Meshable-v((?:0|[1-9][0-9]{0,8})\.(?:0|[1-9][0-9]{0,8})\.(?:0|[1-9][0-9]{0,8}))\.zip$/.exec(text.trimEnd());
    if (full) return {release:full[2],parts:[full[1]]};
    const entries = new Map(); let release;
    for (const line of text.trimEnd().split(/\r?\n/)) {
      const row = /^([a-f0-9]{64}) [ *](\S+)$/.exec(line);
      const name = row && releaseName.exec(row[2]);
      if (!name || entries.has(name[2]) || (release && release !== name[1])) throw new Error('Invalid, duplicate or mixed-version release checksum entry.');
      release=name[1]; entries.set(name[2],row[1]);
    }
    const parts=[entries.get('Part-1-of-2.zip'),entries.get('Part-2-of-2.zip')];
    const manifest=entries.get('Combined-File-Manifest.tsv');
    if (!parts.every(validHash) || parts[0]===parts[1] || !validHash(manifest)) throw new Error('Both distinct archive digests and the combined manifest digest are required.');
    return {release,parts,manifest};
  }
  async function checkArchivePair(checksums, files, manifest, digestBytes) {
    const expected=parseChecksums(checksums);
    if (expected.parts.length===1) {
      if (!Array.isArray(files) || files.length!==1 || manifest)
        throw new Error('Select one full ZIP and leave the split manifest empty.');
      const file=files[0];
      if (!file || !Number.isSafeInteger(file.size) || file.size<1 || file.size>archiveLimit)
        throw new Error('Select a full ZIP no larger than 64 MiB.');
      const bytes=await file.arrayBuffer();
      if (bytes.byteLength!==file.size || await digestBytes(bytes)!==expected.parts[0])
        throw new Error('Full archive digest mismatch. Do not extract or deploy.');
      return {release:expected.release,parts:1,manifest:false};
    }
    if (!Array.isArray(files) || files.length!==2 || files.some(f=>!f || !Number.isSafeInteger(f.size) || f.size<1 || f.size>archiveLimit)) throw new Error('Select exactly two ZIP files, each no larger than 64 MiB.');
    if (!manifest || !Number.isSafeInteger(manifest.size) || manifest.size<1 || manifest.size>4*1024*1024) throw new Error('Select the combined file manifest (4 MiB maximum).');
    const match=[];
    for (const f of files) {
      const bytes=await f.arrayBuffer();
      if (bytes.byteLength!==f.size) throw new Error('Selected archive changed or could not be read.');
      const part=expected.parts.indexOf(await digestBytes(bytes));
      if (part<0 || match.includes(part)) throw new Error('Archive bytes do not match both distinct release parts. Do not extract or deploy.');
      match.push(part);
    }
    const manifestBytes=await manifest.arrayBuffer();
    if (manifestBytes.byteLength!==manifest.size || await digestBytes(manifestBytes)!==expected.manifest) throw new Error('Combined file manifest digest does not match. Do not deploy.');
    return {release:expected.release,parts:2,manifest:true};
  }
  function mountPair(doc,digestBytes) {
    const root=doc.getElementById('deployment-pair-check'); if(!root)return;
    const get=id=>doc.getElementById(id);
    const sums=get('pair-checksums'), archives=get('pair-archives'), manifest=get('pair-manifest'), check=get('pair-verify'), clear=get('pair-clear'), result=get('pair-result');
    let revision=0;
    function invalidate(){revision++; result.textContent='Not verified. Select the trusted checksum list and full ZIP, or the complete split set.';}
    for(const input of [sums,archives,manifest])input.addEventListener('change',invalidate);
    clear.addEventListener('click',()=>{for(const input of [sums,archives,manifest])input.value='';invalidate();});
    check.addEventListener('click',async()=>{
      invalidate();const ticket=revision;result.textContent='Computing local SHA-256 checksums…';
      const list=sums.files[0], selected=Array.from(archives.files), combined=manifest.files[0];
      try{
        if(!list || !Number.isSafeInteger(list.size) || list.size<1 || list.size>checksumLimit)throw new Error('Select the trusted release SHA256SUMS file (16 KiB maximum).');
        const checksumBytes=await list.arrayBuffer();
        if(checksumBytes.byteLength!==list.size)throw new Error('Checksum list changed or could not be read.');
        const text=new TextDecoder('utf-8',{fatal:true}).decode(checksumBytes);
        const checksumDigest=await digestBytes(checksumBytes);
        if(ticket!==revision)return;
        const verified=await checkArchivePair(text,selected,combined,digestBytes);
        if(ticket!==revision)return;
        if(verified.parts===1){
          result.textContent=`Version ${verified.release}: full ZIP matches the supplied checksum. Extract once into a clean project directory. Split preflight does not apply. This check does not establish authenticity.`;
          return;
        }
        result.textContent=`Version ${verified.release}: both distinct ZIPs and combined manifest match the supplied checksums. This is transport integrity only; not authority, archive safety, installation or live verification.\nOptional owner panel preflight command (after private staging): run_verify_site.py update-preflight ${verified.release} ${checksumDigest}`;
      }catch(e){if(ticket===revision)result.textContent='Not verified: '+e.message;}
    });
    root.hidden=false;
  }
  function mount(doc, digest) {
    const root=doc.getElementById('deployment-local-check');
    if (!root) return;
    const get=id=>doc.getElementById(id);
    const expected=get('expected-identity'), observed=get('observed-identity'), file=get('expected-file'), use=get('use-running-identity'), compare=get('compare-identities'), clear=get('clear-identities'), result=get('identity-result'), details=get('identity-details'), advice=get('identity-advice');
    let revision=0;
    function invalidate() { revision++; result.textContent='Not compared. Review both inputs.'; details.textContent=''; advice.textContent=''; }
    function error(message) { result.textContent='Cannot compare identities.'; details.textContent=''; advice.textContent=message; }
    expected.addEventListener('input',invalidate); observed.addEventListener('input',invalidate);
    file.addEventListener('change',async()=>{
      invalidate(); expected.value=''; const ticket=revision; const chosen=file.files[0];
      if (!chosen) return;
      if (chosen.size>limit) { error('Manifest exceeds 128 KiB. Select DEPLOYMENT-ID.txt only.'); return; }
      try { const text=await chosen.text(); if(ticket===revision) expected.value=text; } catch (_) { if(ticket===revision) error('Unable to read the selected local file.'); }
    });
    use.addEventListener('click',()=>{
      invalidate(); observed.value=JSON.stringify({project_version:root.dataset.version,build_id:root.dataset.build,package_match:root.dataset.match==='true'},null,2);
    });
    compare.addEventListener('click',async()=>{
      invalidate(); const ticket=revision;
      result.textContent='Checking manifest inventory and reported identities…';
      try {
        const checked=await inspect(expected.value,observed.value,digest);
        if(ticket!==revision)return;
        const [summary,next]=messages[checked.code]; result.textContent=summary;
        details.textContent=`Expected: ${checked.expectedVersion} / ${checked.expectedBuild}\nReported: ${checked.observedVersion} / ${checked.observedBuild}\nManifest inventory: ${checked.count} declared files\nReported package match: ${checked.packageMatch ? 'yes' : 'no'}`;
        advice.textContent=next;
      } catch(e) { if(ticket===revision) error(e.message); }
    });
    clear.addEventListener('click',()=>{expected.value='';observed.value='';file.value='';invalidate();});
    root.hidden=false;
  }
  return {inspect,mount,limit,parseChecksums,checkArchivePair,mountPair,archiveLimit};
})();
if (typeof module !== 'undefined' && module.exports) module.exports=DeploymentCheck;
if (typeof document !== 'undefined') {
const digestBytes=async bytes=>{
  if (!globalThis.crypto || !crypto.subtle) throw new Error('Secure browser SHA-256 is unavailable. Use HTTPS or the Python verifier.');
  const hashed=await crypto.subtle.digest('SHA-256',bytes);
  return Array.from(new Uint8Array(hashed),x=>x.toString(16).padStart(2,'0')).join('');
};
DeploymentCheck.mount(document,text=>digestBytes(new TextEncoder().encode(text)));
DeploymentCheck.mountPair(document,digestBytes);
}
