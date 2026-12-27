"use strict";
// Asks the server once for the current firmware, shows how the build goes and
// opens the installer when it is ready. It never touches USB.
(() => {
  const byId = id => document.getElementById(id);
  const openInstaller = byId("open-available-installer"), recovery = byId("firmware-recovery");
  function ensureFirmware() {
    const label = byId("automatic-build-status");
    if (!label || !window.isSecureContext) return;
    const deck = label.dataset?.board === "deck";
    const query = deck ? "?device=deck" : "";
    const started = byId("build-started"), elapsed = byId("build-elapsed");
    const clock = () => typeof performance !== "undefined" ? performance.now() : Date.now();
    let latest = null, observedAt = 0, checking = false, requested = false;
    const messages = {
      not_started:"Firmware has not been built yet.",
      in_progress:"Build in progress",
      available:"Firmware is available. Open the installer.",
      failed:"Build failed. Check the saved build status.",
      interrupted:"Build is no longer confirmed running. Check the build console.",
      built_not_installable:"Build finished. No installable firmware is available yet.",
      not_ready:"Build prerequisites are not ready. Check the build console."
    };
    const buildReasons = {
      runtime_not_eligible:"Compilation completed, but this image is not an eligible experimental Pager runtime.",
      release_verification_failed:"Compilation completed, but the firmware could not pass installer verification.",
      no_verified_candidate:"The build request ended without a verified firmware candidate."
    };
    // Path-free reasons for a failed build, named from the server's private logs.
    const failReasons = {
      compiler_killed:"The server stopped the compiler, usually because the hosting account hit its memory limit. Site owner: restart the app in cPanel; the next Meshable version builds again.",
      out_of_memory:"The build ran out of memory under the hosting account's limit. Site owner: restart the app in cPanel; the next Meshable version builds again.",
      disk_full:"The server ran out of disk space during the build. Site owner: free some space; the next Meshable version builds again.",
      process_limit:"The server refused to start another build process (hosting process limit). Site owner: restart the app in cPanel; the next Meshable version builds again.",
      output_limit:"The build produced more output than its private log allows. Site owner: check the build console.",
      tool_timeout:"A build step took longer than its time limit. Site owner: check the build console.",
      compile_error:"The compiler reported an error in this version. Site owner: report it; the build console has the details."
    };
    // Path-free reasons from the server when its firmware builder is not set up.
    const setupReasons = {
      builder_setup_required:"Firmware build tools are not set up on this server yet. Site owner: run backend/run_sdk_setup.py once in the hosting panel; the build then starts by itself.",
      builder_setup_running:"Installing firmware build tools on this server. This can take an hour; the firmware build starts by itself afterwards.",
      builder_setup_failed:"Installing the firmware build tools failed. Site owner: check the build console.",
      builder_setup_interrupted:"Installing the firmware build tools stopped before finishing. Site owner: check the build console.",
      private_storage_unavailable:"The server's private build folder can't be used. Site owner: the project folder must not be group-writable and meshable-private must be 700."
    };
    const stages = {
      started:"Checking the build environment", "source-inventory":"Checking source files",
      "sdk-pin":"Checking ESP-IDF", preflight:"Checking build tools",
      first:"Compiling "+(deck?"T-Deck Plus":"Pager")+" firmware (1 of 2)",
      second:"Compiling "+(deck?"T-Deck Plus":"Pager")+" firmware again (2 of 2)",
      "repeat-comparison":"Comparing both builds", "offline-inspection":"Inspecting firmware",
      "public-summary":"Preparing build report", "private-candidate":"Packaging firmware",
      "final-consistency":"Verifying the finished package"
    };
    function buildMessage(data) {
      if (["in_progress","failed","interrupted"].includes(data.state) && Object.hasOwn(stages,data.stage))
        return messages[data.state] + " · " + stages[data.stage];
      if (data.state === "not_ready" && Object.hasOwn(setupReasons,data.reason)) return setupReasons[data.reason];
      if (data.state === "failed" && Object.hasOwn(failReasons,data.reason)) return failReasons[data.reason];
      return data.state === "built_not_installable" && Object.hasOwn(buildReasons,data.reason)
        ? buildReasons[data.reason] : messages[data.state];
    }
    const panel=byId("build-panel");
    let offline=false;
    function summary(state,message,step,version) {
      if(!panel)return;
      panel.dataset.state=state;
      byId("build-version").textContent=version ? "v"+version : "";
      const help=byId("build-help");
      if(state==="attention")help.open=true;
      byId("poll-note").hidden=state==="available";
      byId("build-next").textContent={
        in_progress:"Keep this tab open. Each device has its own firmware, and the server compiles it twice to check both copies match. When it finishes, review the installation checks before connecting USB.",
        available:"Firmware is ready. Stop any active USB monitor before installing.",
        offline:"Trying to reconnect. The last confirmed build time is shown above when available.",
        attention:"Open the build diagnostics below to check the saved result.",
        not_started:"The server will build this firmware automatically. No upload is needed."
      }[state] || "";
      window.flashConsole?.build(message,state,step);
    }
    function tick() {
      if (offline || !latest || !elapsed) return;
      if (panel) byId("build-clock").hidden=!Number.isFinite(latest.started_at_ms);
      if (!Number.isFinite(latest.started_at_ms)) { elapsed.textContent = ""; return; }
      const active = latest.state === "in_progress";
      if (!active && !Number.isFinite(latest.ended_at_ms)) {
        elapsed.textContent = "Elapsed time unavailable"; return;
      }
      const end = active ? latest.server_time_ms + Math.max(0,clock()-observedAt) : latest.ended_at_ms;
      const secs = Math.max(0,Math.floor((end-latest.started_at_ms)/1000));
      const hh = String(Math.floor(secs/3600)).padStart(2,"0");
      const mm = String(Math.floor(secs%3600/60)).padStart(2,"0");
      const ss = String(secs%60).padStart(2,"0");
      elapsed.textContent = (panel ? "" : "Elapsed: ") + hh + ":" + mm + ":" + ss;
    }
    function show(data) {
      const wasAvailable = latest?.state === "available";
      offline=false; latest=data; observedAt=clock();
      label.textContent=(deck ? buildMessage(data).replace("Pager runtime","T-Deck Plus runtime") : buildMessage(data)) + (data.version ? " · v"+data.version : "");
      if (started) started.textContent=Number.isFinite(data.started_at_ms)
        ? "Started: "+new Date(data.started_at_ms).toLocaleString(undefined,{year:"numeric",month:"short",day:"numeric",hour:"numeric",minute:"2-digit",second:"2-digit",timeZoneName:"short"})
        : "";
      tick();
      if(panel){
        const state=["in_progress","available","not_started"].includes(data.state)?data.state:"attention";
        const detail=state==="in_progress" && Object.hasOwn(stages,data.stage) ? stages[data.stage] :
          (deck ? buildMessage(data).replace("Pager runtime","T-Deck Plus runtime") : buildMessage(data));
        label.textContent=state==="in_progress" ? "Build in progress" : state==="available" ? "Firmware ready" : detail;
        summary(state,detail,data.stage,data.version);
      }
      if (data.state==="available") {
        void prepareOther();
        if (openInstaller) openInstaller.hidden=false;
        // Re-enter through the server's consent page once. The query keeps a
        // stale page from reloading in a loop.
        if (openInstaller && !window.flashConsole?.busy && !wasAvailable && window.location?.pathname==="/install" &&
            !window.location.search?.includes("ready=") && /^0[.]1[.][0-9]{3}$/.test(data.version)) {
          const device=label.dataset?.device || (deck ? "deck" : "pager");
          window.location.replace("/install?"+(device!=="pager"?"device="+encodeURIComponent(device)+"&":"")+"ready="+data.version);
        }
      } else if (wasAvailable && openInstaller) {
        openInstaller.hidden=true;
        recovery.hidden=false;
      }
    }
    // v0.1.235: once this device's firmware is ready, ask once for the other
    // device's build too, so switching devices does not start from zero.
    // Same one-build request as below; the server still builds one at a time.
    let otherRequested=false;
    async function prepareOther() {
      if(otherRequested || window.location?.pathname!=="/install")return;  // never from the home page
      otherRequested=true;
      const other=deck ? "" : "?device=deck";
      try {
        const r=await fetch("/api/v1/firmware-build"+other,{method:"GET",cache:"no-store",credentials:"same-origin",redirect:"error"});
        const data=r.ok ? await r.json() : null;
        if(!data || data.state!=="not_started")return;
        await fetch("/api/v1/ensure-firmware"+other,{method:"POST",credentials:"same-origin",
          cache:"no-store",redirect:"error",headers:{"Content-Type":"application/octet-stream","X-Meshable-Build":"current-v1"},body:"current"});
      } catch (_) { /* optional; that device's own page builds it otherwise */ }
    }
    async function startBuild() {
      requested=true;
      label.textContent="Requesting firmware build…";
      summary("not_started",label.textContent,null,latest?.version);
      try {
        // This request stays attached; the independent read-only poll below
        // continues on this page and every other visitor's page.
        await fetch("/api/v1/ensure-firmware"+query,{method:"POST",credentials:"same-origin",
          cache:"no-store",redirect:"error",headers:{"Content-Type":"application/octet-stream","X-Meshable-Build":"current-v1"},body:"current"});
      } catch (_) { /* the read-only status, not the POST, is authoritative */ }
      await poll();
    }
    async function poll() {
      if(checking)return;
      checking=true;
      const controller=new AbortController();
      const timeout=setTimeout(()=>controller.abort(),8000);
      let launch=false;
      try {
        const r=await fetch("/api/v1/firmware-build"+query,{method:"GET",cache:"no-store",credentials:"same-origin",redirect:"error",signal:controller.signal});
        if(!r.ok)throw Error("Build status unavailable");
        const data=await r.json();
        if(!data || !Object.hasOwn(messages,data.state) || !Number.isFinite(data.server_time_ms)
           || (data.state==="in_progress" && !Number.isFinite(data.started_at_ms)))throw Error("Invalid build status");
        show(data);
        launch=data.state==="not_started"&&!requested;
        if(data.state==="not_started"&&requested)label.textContent="Build request sent; waiting for server confirmation.";
      } catch (_) {
        offline=true;
        summary("offline","Reconnecting to build status…",null,latest?.version);
        label.textContent=latest ? buildMessage(latest)+" · last confirmed status; reconnecting…" : "Build status unavailable; retrying in 10 seconds.";
      } finally {clearTimeout(timeout);checking=false;}
      if(launch)void startBuild();
    }
    // Independent one-second display clock and ten-second read-only polling.
    // Neither causes another build request.
    setInterval(tick,1000);
    setInterval(poll,10000);
    poll();
  }
  ensureFirmware();
})();
