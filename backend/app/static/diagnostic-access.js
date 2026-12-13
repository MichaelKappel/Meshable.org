'use strict';
(async () => {
  const status = document.getElementById('diagnostic-access-status');
  const report = document.getElementById('diagnostic-access-report');
  const match = /^#token=([0-9a-f]{64})$/.exec(window.location.hash);
  window.history.replaceState(null, '', '/admin/access');
  if (!match) { status.textContent = 'Open the current private diagnostic link from File Manager.'; return; }
  try {
    const response = await fetch('/admin/access', {method:'POST', credentials:'omit', cache:'no-store', redirect:'error', headers:{'Content-Type':'application/octet-stream','X-Meshable-Admin':'diagnostic-access-v1'}, body:match[1]});
    const data = await response.json();
    status.textContent = response.ok ? 'Diagnostic report. Copy the JSON below to share it.' : 'Diagnostic access unavailable (' + response.status + '). Refresh setup and reopen the private file.';
    report.textContent = JSON.stringify(data, null, 2);
  } catch (_) { status.textContent = 'Diagnostic access failed. Refresh setup and reopen the private file.'; }
})();
