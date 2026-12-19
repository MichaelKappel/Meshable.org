# Portable Profiles prepublication review

## Release decision

Publish as an experimental offline notebook only. The website and host tests can demonstrate the workflow. Real board reliability, storage durability and confidentiality remain separate questions. Do not use for sensitive or irreplaceable field data.

## Additional v210 review

New profiles write two complete generations before the saved indication. A later save updates the inactive file and checks both files again. The host test interrupts one simulated in-place update at every byte boundary, including zero and the complete 704 bytes. It checks for exactly the prior or intended text. This does not simulate FAT table corruption, controller caches or a real loss of power. A file shorter than its eight-byte header causes read-only recovery if its peer is valid. An unsupported header blocks opening.

The firmware compares a fresh SD identifier with the SDK mount record. It retains local-session isolation on ambiguous mount failures. Two absence results separated by at least 250 ms after detachment permit returning to RAM. These results are inferred from communication errors, so a reader that repeatedly times out can still mimic removal. The device cannot guarantee that a card stays inserted throughout an SDK call.

The Pager drains keyboard events until an idle sample with released inputs. The Deck waits for a quiet keyboard sample and a released trackball. A held setup press no longer changes the Deck view. A different saved note requires Y before replacement. Setup and replacement reviews expire after 30 seconds of inactivity. No storage layout migration is required.

Host tests also cover worker allocation failure and 1,000 cross-device cycles with edits arriving during a pending save. If the storage task cannot start, a detected card blocks local fallback and the display provides restart instructions. Without a detected card, the device shows a RAM-only warning.

Additional acceptance checks include an empty slot at startup, high-rate typing during swaps, a held trackball, a full volume during creation, a stalled reader and a power interrupt between the two initial writes. Check that returning to local RAM never accepts the departing profile’s queued text. Use expendable media only.

## Findings and controls

| Finding | Change | Remaining exposure |
|---|---|---|
| Two notebooks sharing a name could accept each other’s files | New records carry a random 16-byte identifier. Paired records must agree on version, identifier and name, with adjacent generations. | Old records have no identifier. Clones share identifiers. A full copy of a matching pair can replace a notebook. |
| Continuous typing postponed draft saves | A 1.5 second quiet period or 10 seconds of continuous edits makes a snapshot eligible. Eject requests immediate flushing. | Scheduling and card latency can delay completion. Wait for the safe removal screen. |
| Failed saves cleared the text | Keep the note and draft readable on a detected write failure while the card is present. Signal a recovered copy and a full draft. | Removing the card, a power loss or a device fault can discard unsaved changes. |
| A single failed remount could expose local RAM during a swap | Hold the UI through a second probe and reject queued work on a changed card. | Presence is inferred from card communication. Repeated reader errors can look like removal. Polling cannot guarantee continuous physical identity through a write or format. |
| Formatting could erase data before detecting unsupported text | Validate the active snapshot first. Require explicit review, the full erase phrase and a fresh check for existing records. | Erasure and saving are separate operations. A failure after erasure is irreversible. Back up first. |
| A damaged or unfamiliar record might be overwritten | Check lengths, magic, text, flags, reserved bytes, generation, CRC and exact readback. Block unknown formats and stale snapshots. | Two files on one FAT volume share a failure domain. CRC detects accidental corruption and offers no authentication. |

## Compatibility

Existing MSHNOTE1 profiles retain their layout when edited. New profiles use MSHNOTE2 with bytes 676 through 691 assigned to the profile identifier. Both formats store 704 bytes per slot. The prior firmware rejects version 2. Upgrade both devices before creating a new card. Never merge backup folders. Keep both files from the same ejection together. A confirmed restore on a spare card is the best backup check.

## Repeatable checks

The CMake test portable_profile_stub_contract exercises the shared storage logic using simulated media. Cases include ten profiles, swapped pending writes, cancellation, format target replacement, first boot after state loss, damaged records, every single-bit mutation of one 704-byte legacy record, continuous editing, capacity, mixed same-name cards, stale files, failed save visibility and rapid replacement. The backend discovery suite covers the homepage link, guide controls, recovery terms, HEAD, canonical metadata and sitemap.

## Hardware acceptance before broader rollout

Use disposable cards with synthetic, unique notes. Record firmware identifiers, both board revisions, card model and capacity, operation duration and each observed result. Keep private files and card identifiers out of support logs.

1. Complete the hosted SDK builds for both targets. Boot each with no card and with a known FAT32 card. Verify the display, battery sampling and keyboard remain responsive during reads and saves.
2. Create two profiles with identical names and different contents. Move each in both directions, then repeat across ten cards. Verify draft, note, view and local session isolation. Verify no local input is accepted on the ejected screen.
3. Test an almost full card, a damaged file, a missing slot and an unreadable volume. No silent formatting or cross-card write is acceptable. Confirm the write failure screen retains recoverable text.
4. On disposable media only, interrupt a save and repeat during safe eject. Check both files and the FAT volume on another reader. Stop rollout on a falsely reported successful save, wrong profile, erased unrelated file or unexpected fallback.
5. Restore a backup to a spare card. Eject and remove it, reflash both boards and reinsert. Confirm the most recent verified contents and the compatibility behavior with older firmware.
6. Exercise the destructive path only on an expendable card. Cancel at each step, replace the card before final confirmation and verify no erase. Finally confirm intentionally and verify the resulting snapshot.
