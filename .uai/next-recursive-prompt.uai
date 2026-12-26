# next-recursive-prompt
record: dualmesh.next-recursive-prompt
review_state: inspected; human review pending
version_evidence: docs/long-term-memory/research/version-transition.txt

Continue Meshable OS from the complete root ZIP of v0.1.250, the newest one delivered. Meshable is experimental firmware for the LILYGO T-LoRa Pager and T-Deck Plus, with the website https://meshable.org that builds it on its own host and installs it over USB. People who know nothing about mesh networks should be able to set it up and reach someone.

## Start

1. Check the ZIP's SHA-256 against the one the owner gives, extract it once into a new folder, and run `python tools/version.py check` and `python tools/verify_handoff.py` there. Both must pass. A clone of the public repository is as good once both pass in it (they do for v247; check-ins up to v244 were incomplete).
2. Read AGENTS.md, then `.uai/startup-packet.uai` and the records in the order of `.uai/index.uai`. [Progress](progress.uai#current-root-milestone) says what exists, what was seen on a device and what was verified; [next actions](next-actions.uai#current-maintenance-priority) has the one list of owner tests and agent work; [operations](operations.uai#release-procedure) has the commands for every check, build and package.
3. Totem, Taboo and Talisman are protected. The owner's amendments of December 17 are intentional; preserve them.
4. Read the owner's newest message. Device results come before any plan.

## Where things stand

- v0.1.250 answers what a field test with three devices asks: **Show the way** on a contact lists the devices a message travels over and how strong each link is, on Meshtastic by a trace route that our devices also answer and write themselves into, on MeshCore from the learned route. MeshCore has private channels, shared by invitation or as a QR code in its apps' own format. Found on the way: a radio chip that stopped answering was switched off and on about 50 times a second for as long as it lasted; now the pauses grow, and one that did not start is tried again by itself. Nothing of it has run on a device. [Way](../docs/long-term-memory/architecture/passing-messages-on.md#showing-the-way-v01250), [channels](../docs/long-term-memory/architecture/meshcore.md#private-channels-v01250).
- v249 makes updating safe to try: the installer looks at the device first, refuses locked chips and the wrong board, says on its button what happens to saved data and proves afterwards that it did not change; images name their version and board. The firmware no longer erases saved data it cannot read; it asks. Both devices show an invitation as a QR code for a phone camera, and names of people heard survive a restart. Nothing of it has run on a device. [Installer](../docs/long-term-memory/architecture/web-installer.md#implemented-contract).
- v248 (owner request) passes messages on for others: on Meshtastic every device by default and by the current stock rules, on MeshCore only on the frequencies for groups without a repeater. Not run on a device. [Rules](../docs/long-term-memory/architecture/passing-messages-on.md#implemented-contract).
- v247 fixed the most serious fault so far: with Bluetooth off nothing was ever sent over LoRa. It also made private networks usable, with invitations and marks that say whether a delivery is proven. Not run on a device. [Design](../docs/long-term-memory/architecture/private-networks-and-delivery.md#implemented-contract).
- v246 gave both devices chimes, the Pager vibration and every printed symbol; not heard, felt or typed on a device either. [Design](../docs/long-term-memory/architecture/sounds-and-typing.md#implemented-contract).
- Seen on real devices so far: installs from the site and starts on the LR1121 Pager (v211, v228, v243), private messages both ways between the Pager and the T-Deck Plus (v236, over Bluetooth), touch on the T-Deck Plus. Not reported yet: any LoRa message between devices, any stock Meshtastic or MeshCore node, NFC, SD identities, anything new since v237 on the T-Deck Plus and since v244 on any device.
- Still open from 2026-12-23: the LR1121 Pager with v243 restarted twice by itself at 8% battery, most likely because the supply dropped (inference). Since v245 the boot log names the cause (`Start reason: ...`), and LoRa stays off after three unexpected restarts in a row.
- On 2026-12-25 at 13:00 the live site still ran v243 and the public repository held a complete v247; v248 and v249 were in neither. Devices get nothing newer from the site until the owner deploys.

## Do next

1. With an owner report: find the cause in the log or photo, fix it, add a test that would have caught it, record the result in progress with version and device. For restarts read `Start reason:` first: a voltage drop confirms the supply explanation; a program fault prints a backtrace to decode with the matching ELF; a watchdog names the task. `Main task stack: N bytes never used` should stay above 4,000. For LoRa: "retrying" means the radio or the queue refused, "out of range" means no receipt came, "Waits until only they can read it." means an invitation without the contact's key; compare region, preset and channel on both devices first. If the outer two of three devices do not reach each other, use Show the way and look at the middle one: Help relay messages on, "Passed on for others" counting, battery. `LoRa radio trouble: N` in the boot log means that the radio chip stopped answering. For an install: the card "Your device" in the log (lines DEVICE) says what the installer found; `Features:` of a T-Deck Plus settles its check. For sound: "not working" in the row means a failed transfer or output; silence without it means pins, amplifier or loudness.
2. Without a report: take the largest connected piece from the agent list in [next actions](next-actions.uai#current-maintenance-priority), in its order: mesh follow-ups, then test gaps and code quality. The larger flash layout needs the owner's word first, because every device would be erased once.
3. Improve the website and its manual in the same round, visibly. The first two chapters are for real devices; the later ones are for the simulator and for developers.

## Rules

- No push, deployment, workflow start, release, flashing or installer unlock by the agent. No passwords, keys or private logs. One root ZIP; host overlays and private data on the host are preserved; a failed host build version is never replayed.
- Never an automatic bridge between networks. No power or region change before a regulatory review of report A10. An SD card is a complete identity, its keys unencrypted by the owner's choice; a card that cannot be read is never written. Touch is two-step on every screen.
- Every delivered change to firmware or website raises the shared version by a patch step; a round that changes only memory or handoff files keeps it.
- Never report a pass that was not run in that round, and never call a simulated chip a device. Before saying that the host can build it, run `tools/native_build_host.py --candidate` for both devices as an ordinary user.
- Keep [memory in step](memory-maintenance.uai#keeping-memory-and-handoff-in-step): edit records instead of adding status paragraphs, one entry per round in the version record, `python tools/sync_memory.py --write`, then the verifiers.
- End every final reply with "What I need from you" in plain words, the GitHub check-in title and description when files changed, and this next prompt in full.
