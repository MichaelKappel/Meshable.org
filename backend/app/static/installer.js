"use strict";
// Read-only release lookup; hardware access remains prohibited in this preview.
(() => {
  const byId = id => document.getElementById(id);
  const device = byId("device"), variant = byId("variant");
  const checks = ["backup", "recovery", "cable"].map(byId);
  const risk = byId("risk"), cancel = byId("cancel-review");
  const target = "lilygo-tlora-pager-lr1121";
  let request = 0, controller, catalogChecked = false;
  byId("secure").textContent = window.isSecureContext ? "Yes" : "No — HTTPS required";
  byId("serial").textContent = "serial" in navigator ? "Exposed (not permission)" : "Not exposed";
  function update() {
    const matches = device.value === target;
    variant.disabled = !matches;
    if (!matches) variant.checked = false;
    byId("device-status").textContent = matches ? "Development target only — installation locked." : device.value ? "Not a supported target. Do not install LR1121 firmware." : "Select a model to review compatibility.";
    byId("selected-target").textContent = matches ? "T-LoRa Pager LR1121" : device.value ? "Unsupported" : "Not selected";
    for (const check of checks) {
      check.disabled = !variant.checked;
      if (check.disabled) check.checked = false;
    }
    const prepared = variant.checked && checks.every(check => check.checked);
    risk.disabled = !prepared || !catalogChecked;
    if (risk.disabled) risk.checked = false;
    cancel.disabled = !matches;
    byId("risk-status").textContent = !prepared
      ? "Complete the device and backup checks to review the draft."
      : !catalogChecked ? "Wait for the release check to finish or refresh the catalog."
      : risk.checked
        ? "Draft reviewed for this page only. No release selected or USB access granted."
        : "Review the risks above. You can cancel without changing your device.";
    const count = Number(matches) + Number(variant.checked) + checks.filter(c => c.checked).length + Number(risk.checked);
    byId("prep-progress").value = count;
    byId("prep-status").textContent = `${count} of 6 preparation checks complete. Installation remains locked.`;
  }
  async function refresh() {
    // A fresh catalog check always invalidates the previous review.
    catalogChecked = false;
    update();
    const token = ++request;
    if (controller) controller.abort();
    const status = byId("release-status");
    if (device.value !== target) {
      status.textContent = device.value ? "No compatible releases for this target." : "Select a device to check release availability.";
      return;
    }
    controller = new AbortController();
    const active = controller;
    status.textContent = "Checking official release catalog…";
    const timeout = setTimeout(() => active.abort(), 8000);
    try {
      const response = await fetch("/api/v1/releases", {cache: "no-store", credentials: "same-origin", redirect: "error", signal: active.signal});
      if (!response.ok) throw Error("HTTP status");
      const data = await response.json();
      // The current API contract only authorizes an empty, locked catalog.
      // Never interpret a nonempty or unlocked response as installation authority.
      if (!data || !Array.isArray(data.releases) || data.releases.length !== 0 || data.flashing_enabled !== false) throw Error("Unexpected release state");
      if (token !== request) return;
      if (active.signal.aborted) throw Error("Catalog check expired");
      catalogChecked = true;
      status.textContent = "No published Meshable firmware for this device yet.";
      update();
    } catch (_) {
      if (token === request) status.textContent = "Could not verify the official release catalog. Refresh to retry. Installation remains locked.";
    } finally { clearTimeout(timeout); }
  }
  function clearChecks() {
    variant.checked = false;
    update();
  }
  device.addEventListener("change", () => { clearChecks(); refresh(); });
  [variant, ...checks, risk].forEach(el => el.addEventListener("change", update));
  byId("firmware-version").addEventListener("change", clearChecks);
  byId("refresh-releases").addEventListener("click", refresh);
  cancel.addEventListener("click", () => {
    device.value = "";
    clearChecks();
    refresh();
    device.focus();
  });
  window.addEventListener("pageshow", event => {
    if (event.persisted) { clearChecks(); refresh(); }
  });
  window.addEventListener("pagehide", () => {
    ++request;
    if (controller) controller.abort();
    catalogChecked = false;
    clearChecks();
  });
  clearChecks();
  refresh();
})();
