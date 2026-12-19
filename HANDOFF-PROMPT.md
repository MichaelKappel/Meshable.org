# next-recursive-prompt
record: dualmesh.next-recursive-prompt
review_state: inspected; human review pending
version_evidence: docs/long-term-memory/research/version-transition.txt

v211 code-quality and power round. The Pager charges from USB under a bounded, verified BQ25896 policy (640 mA, 4.208 V, watchdog off, termination and 12 h safety timer on, re-applied after a charger reset). The header shows CHARGING, CHARGED, USB POWER or ON BATTERY; the status row shows CHG, FULL or USB; the Power screen shows charger input, phase, faults and the gauge profile. The BQ27220 is provisioned once for the real 1500 mAh cell; if that fails the percentage is a `~` voltage estimate. Battery and charger telemetry is informational, never fatal. A wheel-sampling stall is re-anchored (five times a minute). The two CTest cases that failed since v203 are fixed. See docs/long-term-memory/reports/code-quality-review.md.

v210 verifies both copies at profile creation, checks the mounted card identity, drains stale input on card transitions, distinguishes ambiguous mounts and asks before replacing notes. Physical reader, power-loss and shared bus timing tests are pending.

Continue Meshable OS from this complete root ZIP. Verify incoming SHA-256, extract once, read AGENTS.md and the ordered .uai startup. The explicit December 17 owner amendments to Totem and Taboo are intentional; preserve them. Read the [established root deployment and firmware path](operations.uai#established-root-deployment-and-firmware-path), [current priority](next-actions.uai#current-maintenance-priority) and the [code quality review](../docs/long-term-memory/reports/code-quality-review.md#5-recommended-next-steps-in-order) before acting. Root deployment and the same-host SDK are established. Do not reapply previous patches.

## Current milestone and critical path

Meshable OS 0.1.211 experimental offline Pager runtime with enabled, bounded charging and gauge provisioning. Host CTest, UBSan, ASan and an ESP-IDF 5.5.6 target build pass; nothing is verified on a physical Pager. The diagnostic remains excluded from the installer. Radio and audio are unavailable. Deploy one root ZIP preserving host overlays and private data, restart the existing app, then visit /install; the missing version builds automatically. No manual promotion.

First collect the owner's hardware result for 0.1.211: CHARGING within seconds of plugging in, the percentage after a full charge compared with the factory firmware, whether the display stays on, and what the Power screen shows. Fix what that evidence shows first. Then make keyboard faults recoverable without replaying events, with tests for each interleaving. Run `python tools/check_project.py` and the ESP-IDF target build before every handoff; never report a pass that was not run in that round. Preserve single-root delivery and the owner's GitHub check-in workflow.
