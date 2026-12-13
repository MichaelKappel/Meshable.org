'use strict';
// Local identity comparison only. The Python verifier checks actual package and HTTP bytes.
const DeploymentCheck = (() => {
  const limit = 131072;
  const hex = /^[a-f0-9]{64}$/;
  const version = /^(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})$/;
  const fixed = ['.htaccess','DEPLOY.md','START-HERE.md','passenger_wsgi.py','requirements.txt','review_candidate.py','run.py','setup_admin.py','setup_diagnostics.py','verify_deployment.py','source_bootstrap.py','run_attached_probe.py','run_hosted_native.py'];
  const panelEntries = ['run_sdk_setup.py', 'run_sdk_recovery.py', 'run_firmware_build.py', 'run_verify_site.py'];
  const inspectionEntries = ['run_inspection_recovery.py'];
  const brandAssets = ['app/static/meshable-logo.png','app/static/favicon-16.png','app/static/favicon-32.png','app/static/meshable-hero.webp'];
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
  return {inspect,mount,limit};
})();
if (typeof module !== 'undefined' && module.exports) module.exports=DeploymentCheck;
if (typeof document !== 'undefined') DeploymentCheck.mount(document,async text=>{
  if (!globalThis.crypto || !crypto.subtle) throw new Error('Secure browser SHA-256 is unavailable. Use HTTPS or the Python verifier.');
  const bytes=await crypto.subtle.digest('SHA-256',new TextEncoder().encode(text));
  return Array.from(new Uint8Array(bytes),x=>x.toString(16).padStart(2,'0')).join('');
});
