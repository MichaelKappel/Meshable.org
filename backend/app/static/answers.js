"use strict";
// Finite AG-UI response per question. No chat input, tool calls or reconnects.
(() => {
  const get = id => document.getElementById(id);
  const picker = get("answer-picker"), topic = get("answer-topic");
  const result = get("answer-result"), source = get("answer-source");
  if (!picker || !topic || !result || !source || !window.fetch || !window.AbortController) return;
  const version = document.body.dataset.projectVersion;
  let active;

  function readSnapshot(text, key) {
    if (text.length > 8192) throw Error("Oversized answer");
    const events = text.trimEnd().split(/\r?\n\r?\n/).map(frame => {
      if (!frame.startsWith("data: ")) throw Error("Invalid frame");
      return JSON.parse(frame.slice(6));
    });
    const [start, state, end] = events;
    if (events.length !== 3 || start.type !== "RUN_STARTED" || end.type !== "RUN_FINISHED" ||
        start.threadId !== "meshable-" + key || start.threadId !== end.threadId ||
        typeof start.runId !== "string" || !start.runId || start.runId !== end.runId ||
        state.type !== "STATE_SNAPSHOT" || state.snapshot.projectVersion !== version ||
        state.snapshot.flashingEnabled !== false) throw Error("Unexpected run");
    const row = state.snapshot.answer;
    if (row.id !== key || typeof row.answer !== "string" || !row.answer ||
        typeof row.label !== "string" || !row.label || typeof row.source !== "string" ||
        !/^https:\/\/meshable\.org\/[a-z0-9-]+(?:\/[a-z0-9-]+)*(?:#[a-z0-9-]+)?$/.test(row.source)) throw Error("Invalid source");
    return row;
  }

  function clear() {
    if (active) active.abort();
    active = null;
    source.hidden = true;
    source.removeAttribute("href");
    source.textContent = result.textContent = "";
    result.removeAttribute("aria-busy");
  }

  topic.addEventListener("change", async () => {
    clear();
    const key = topic.value;
    if (!/^[a-z-]{1,32}$/.test(key)) return;
    const run = new AbortController();
    active = run;
    const timer = setTimeout(() => run.abort(), 8000);
    result.setAttribute("aria-busy", "true");
    result.textContent = "Loading answer…";
    try {
      const response = await fetch("/api/v1/ag-ui/answers/" + key, {
        credentials: "omit", redirect: "error", cache: "no-store",
        headers: {Accept: "text/event-stream"}, signal: run.signal
      });
      if (!response.ok || response.headers.get("content-type")?.split(";")[0] !== "text/event-stream")
        throw Error("Answer unavailable");
      const row = readSnapshot(await response.text(), key);
      if (active !== run) return;
      if (run.signal.aborted) throw Error("Timed out");
      result.textContent = row.answer;
      source.href = row.source.slice("https://meshable.org".length);
      source.textContent = row.label;
      source.hidden = false;
    } catch (_) {
      if (active === run) result.textContent = "Could not verify this answer. Open the full list below.";
    } finally {
      clearTimeout(timer);
      if (active === run) {
        result.removeAttribute("aria-busy");
        active = null;
      }
    }
  });
  window.addEventListener("pagehide", () => { clear(); topic.value = ""; });
  topic.value = "";
  picker.hidden = false;
})();
