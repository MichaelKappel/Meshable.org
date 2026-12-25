# next-recursive-prompt
record: dualmesh.next-recursive-prompt
review_state: inspected; human review pending
version_evidence: docs/long-term-memory/research/version-transition.txt

Continue Meshable OS from the complete root ZIP of v0.1.247, the newest one delivered. Meshable is experimental firmware for the LILYGO T-LoRa Pager and T-Deck Plus, with the website https://meshable.org that builds it on its own host and installs it over USB. People who know nothing about mesh networks should be able to set it up and reach someone.

## Start

1. Check the ZIP's SHA-256 against the one the owner gives, extract it once into a new folder, and run `python tools/version.py check` and `python tools/verify_handoff.py` there. Both must pass. Do not start from a clone of the public repository until these pass in the clone too: up to v244 its check-ins missed every file whose size had not changed, the memory records among them.
2. Read AGENTS.md, then `.uai/startup-packet.uai` and the records in the order of `.uai/index.uai`. [Progress](progress.uai#current-root-milestone) says what exists, what was seen on a device and what was verified; [next actions](next-actions.uai#current-maintenance-priority) has the one list of owner tests and agent work; [operations](operations.uai#release-procedure) has the commands for every check, build and package.
3. Totem, Taboo and Talisman are protected. The owner's amendments of December 17 are intentional; preserve them.
4. Read the owner's newest message. Device results come before any plan.

## Where things stand

- v0.1.247 fixes the most serious fault so far: with Bluetooth off nothing was ever sent over LoRa, because message numbers came from the Bluetooth stack's random source. Random numbers now come from a generator seeded at the start from the chip's own noise. The same round made private networks usable: started with or without tamper protection (AEAD), shared with a contact by an invitation that carries the key to them alone, left only after a question, on the same frequency as before, so contacts on the public channel can still be reached; a receipt lost on the way is given again; and the marks in the chat say whether a delivery is proven. Nothing of it has run on a device. [Design](../docs/long-term-memory/architecture/private-networks-and-delivery.md#implemented-contract).
- v246 gave both devices chimes, the Pager vibration and every printed symbol; not heard, felt or typed on a device either. [Design](../docs/long-term-memory/architecture/sounds-and-typing.md#implemented-contract).
- Seen on real devices so far: installs from the site and starts on the LR1121 Pager (v211, v228, v243), private messages both ways between the Pager and the T-Deck Plus (v236, over Bluetooth), touch on the T-Deck Plus. Not reported yet: any LoRa message between devices, any stock Meshtastic or MeshCore node, NFC, SD identities, anything new since v237 on the T-Deck Plus and since v244 on any device.
- Still open from 2026-12-23: the LR1121 Pager with v243 restarted twice by itself at 8% battery, most likely because the supply dropped (inference). Since v245 the boot log names the cause (`Start reason: ...`), and LoRa stays off after three unexpected restarts in a row.
- On 2026-12-24 at 17:35 the live site still ran v243 and the public repository was at v244 with eleven older files in it; a deployment and a check-in of the newest ZIP repair both.

## Do next

1. With an owner report: find the cause in the log or photo, fix it, add a test that would have caught it, record the result in progress with version and device. For restarts read `Start reason:` first: a voltage drop confirms the supply explanation; a program fault prints a backtrace to decode with the matching ELF; a watchdog names the task. `Main task stack: N bytes never used` should stay above 4,000. For LoRa: "retrying" means the radio or the queue refused, "out of range" means no receipt came, "Waits until only they can read it." means an invitation without the contact's key; compare region, preset and channel on both devices first. For sound: "not working" in the row means a failed transfer or output; silence without it means pins, amplifier or loudness.
2. Without a report: take the largest connected piece from the agent list in [next actions](next-actions.uai#current-maintenance-priority), in its order: installer checks before keeping data, MeshCore follow-ups, a join link as a QR code on the screen, then test gaps and code quality.
3. Improve the website and its manual in the same round, visibly. The first two chapters are for real devices; the later ones are for the simulator and for developers.

## Rules

- No push, deployment, workflow start, release, flashing or installer unlock by the agent. No passwords, keys or private logs. One root ZIP; host overlays and private data on the host are preserved; a failed host build version is never replayed.
- Never an automatic bridge between networks. No power or region change before a regulatory review of report A10. An SD card is a complete identity, its keys unencrypted by the owner's choice; a card that cannot be read is never written. Touch is two-step on every screen.
- Every delivered change to firmware or website raises the shared version by a patch step; a round that changes only memory or handoff files keeps it.
- Never report a pass that was not run in that round, and never call a simulated chip a device. Before saying that the host can build it, run `tools/native_build_host.py --candidate` for both devices as an ordinary user.
- Keep [memory in step](memory-maintenance.uai#keeping-memory-and-handoff-in-step): edit records instead of adding status paragraphs, one entry per round in the version record, `python tools/sync_memory.py --write`, then the verifiers.
- End every final reply with "What I need from you" in plain words, the GitHub check-in title and description when files changed, and this next prompt in full.
