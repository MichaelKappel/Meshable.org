# Visual language and ease of use (v0.1.218)

Back: [durable pointer ledger](../../../.uai/long-term-memory.uai).

Owner direction, 2026-12-20: "We are trying to make this easy to operate. Do deep dive on UI/UX. We are adding more color and more distinctive UI elements." Builds on the [shared UI foundation](ui-foundation.md#what-exists-now) (v0.1.214); every screen still goes through one renderer and one theme.

## Deep-dive findings

Found by rendering the real app screens to PNG with the new screen gallery (`tools/ui_gallery/`), not by reading code:

1. **LoRa did not start after setup on a new device.** The Meshtastic node number comes from the device ID; the ID needs true random numbers; the device only has them while Bluetooth runs; Bluetooth started off. After the two-question setup the home screen said LORA OFF until the user happened to turn Bluetooth on. Host tests missed it because their links handed out random numbers with Bluetooth off.
2. **The name typed in setup was dropped** for the same reason (it was kept only if an ID already existed). Others saw "Pager 3F10".
3. **The Pager opened on the developer shell** (Networks, Compose Meshtastic, Diagnostics…) in the small font; messaging sat behind "B" on the bottom row.
4. **Prose was clipped at 40 columns** ("…can read i", six notices over 40 characters) and the T-Deck status row was cut off ("GNSS o").
5. **One accent colour, text flush to the left edge, no icons:** screens all looked alike; the T-Deck used the 5×7 alphabet stretched to double height.

## Decisions

- **Front door:** the Pager boots into Meshable (welcome on first start, then Contacts). The old Home screen is the **Device tools** list item; B there returns. The T-Deck already opened on Contacts.
- **Bluetooth starts once** when LoRa is wanted but no device ID exists (after setup), so LoRa starts; it can be turned off afterwards and the ID is kept. The setup name is kept before the ID exists and `ensure_identity()` keeps it. Website guides say so.
- **Colour by section:** each area owns a hue for its title band, focus and emphasis: Contacts mint, pairing sky, network and channel violet, tags pink, settings amber, setup cyan, removal coral; a person's own screens (contact, chat) use their avatar hue.
- **State is never colour-only:** every chip carries words or an icon; focus has a rail, a tinted fill and a chevron; edit has a field fill, underline and caret; delivery shows check marks (shape) and words when it needs attention ("waiting", "not sent").

## Elements

All in `firmware/core/include/meshable/ui/` and drawn by `render_row()`:

| Element | How | Used for |
|---|---|---|
| Title band | `Role::title` filled with the section hue, dark ink, icon first | Every screen |
| Focus row | Hue rail, tinted fill, chevron instead of `>` | Lists |
| Keycaps | Hint rows parse `Key: word` and draw each key as a grey chip, colon hidden | Every key hint |
| Status chips | `mk::ok/warn/danger/key` spans with words: green working, amber needs setup, coral broken, grey off | BT and LoRa on Contacts and the T-Deck status row |
| Avatars | Two initials in a chip of a stable hue per name (`hue_of`, FNV-1a) | Contact rows |
| Channel badge | Violet chip with # and a globe (public) or lock (private) | Channel row |
| Unread badge | Coral chip "N new", right-aligned | Contact and channel rows |
| Bubbles | `mk::out` (mine, right, section tint) and `mk::in` (theirs, left); doubled codes round a message's first and last rows; 27-column wrap | Chat |
| Icons | 28 original 12×16 and 8×12 pixel icons in `markup.hpp` (`ic::bt`, `lora`, `nfc`, `chat`, `check`…) | Titles, menus, delivery marks |
| Code chip | Sky chip around the six-digit pairing code | Pairing |

Markup is zero-width: bytes 0x01–0x1F are style codes and 0x80–0x9B are icons. No user text can carry them, because names, messages, channel names and join tags are validated as printable ASCII before they are stored. `ui::plain()` drops markup (an icon goes with its following space) for text hosts and tests. `Line` holds 72 bytes and clips at 40 visible columns; `ui::para()` word-wraps prose and `ui::spread()` right-aligns.

## Devices

- Pager Meshable screens: legible tier (Spleen 12×24, 40×8) with a 2 px left margin.
- Pager device tools (shell) and T-Deck Plus: Spleen 8×16 (BSD-2-Clause, `tools/ui_font_8x16.py`, pinned commit and hash, notice in `THIRD_PARTY_NOTICES.md`), 1 px margin. T-Deck move key relabelled "Roll".
- Pager presenter and T-Deck painter repaint every row when the section hue changes.

## Verification

- Contrast (computed sRGB, `test_ui`): every role's ink on its fill in all eight section hues, dark ink on every hue chip, text on every tint and on incoming bubbles, and keycaps are all at least 7:1.
- Host tests: markup width, clipping, plain projection, right alignment, wrapping, chip inset, keycaps, bubble rounding, icons on both sizes, strip-equals-whole painting with markup; `cold_start_setup` (a link that, like the device, has no random numbers until Bluetooth runs) checks the setup name is kept and LoRa is on after setup; five screenshot goldens re-recorded after review.
- `ui_gallery_smoke` (CTest) renders 31 screens: Pager device tools plus 15 Pager and 15 T-Deck app screens.
- Target: clean ESP-IDF 5.5.6 builds, 0 warnings: Pager 887,488 bytes (15 % of the 1 MB factory partition free), T-Deck Plus 755,680 bytes (28 % free); icons and the 8×16 font add about 10 KB.
- Not verified: anything on a physical display (colour rendition on the panels, legibility at reading distance, perceived brightness of the hues).

## v0.1.219 additions

- **Device tools Home on the legible tier** (`boards/lilygo/tlora-pager-lr1121/app/home_page.hpp`): the same ten items, order and focus as the compact frame, drawn as a `ui::Page` in amber with icons, BT/LoRa/Saver chips, an unread chip on Inbox, an ON/OFF chip on Energy Saver and keycaps (`B: Meshable`, `P: SD notes`). Input is unchanged (the controller still owns focus); the compact frame is still built underneath, so the published manual examples and shell tests are unaffected. Overlays, a paused draft and every other shell screen keep the compact frame for now.
- New wrench art for `ic::tools` (it read as a pencil).
- v0.1.219 target: clean ESP-IDF 5.5.6 builds, 0 warnings: Pager 888,944 bytes (15 % free), T-Deck Plus 755,744 bytes (28 % free). Full `tools/check_project.py` passes in release, UBSan and ASan profiles (CTest 82/82 including `ui_gallery_smoke` and `ui_screens_published`; backend 238 tests, 3 skipped; tooling 278; JavaScript checks including both installer update scenarios). Gallery screenshots show "Meshable" instead of the version on the T-Deck status row so they do not change with every release.
- **Website screenshots** from the gallery: eight PNGs in `backend/app/static/screen-*.png` on Getting started ("What you will see") and the Bluetooth guide; `tools/ui_screens.py --write` regenerates them and CTest `ui_screens_published` fails when they no longer match the renderer pixel for pixel. Listed in `deployment.py` and `tools/package.py` (`SCREEN_ASSETS`).

## v0.1.220 additions

- **Every other Device tools screen on the legible tier** (`boards/lilygo/tlora-pager-lr1121/app/shell_page.hpp`, `legible_shell`). Rather than a second copy of each screen's words, the shell's own compact frame is reflowed: row 2 "Name | detail" becomes an icon title in the section's hue plus a muted detail line; focused rows become focus rows with `>`; rows of logical keys become the keycap hint; `: ON` / `: OFF` become green / grey chips; long rows wrap at 38 columns so nothing reaches the scroll-cue column. This covers networks, compose, review, inbox, power, diagnostics (all pages), settings, SD workspace and its sub-screens, outbox, send results, countdown and every review overlay (Control Center included), with one rule set, so a screen cannot drift from its compact twin. Hues: violet networks and diagnostics, mint compose and inbox, green power, amber settings and reviews, cyan SD workspace, sky outbox, pink timer, coral destructive screens.
- **Physical keys on keycaps.** The shell names logical actions; the native Pager map (`pager_panel_startup.hpp`) has Enter = Select, ALT = Back, CAPS = Control Center, wheel press = Select. Keycaps and body rows now say Enter, ALT and "Wheel or Enter". Default hint when the shell gives none: "Wheel: move  Enter: open  ALT: back" (or "ALT: back" with nothing to choose).
- **State chips** replace the compact battery row: RADIO BLOCKED, TX HOLD, QUEUE MT n MC n, MUTE or VOL 0, INBOX FULL; nothing when all is ordinary.
- Filler dropped on the legible tier ("Messaging + message alerts independent of display", "Saver shortcut: toggle | Screen off: shortcut"); the countdown reads "1 minute". `ui::para` takes an optional width (default 40, unchanged for every existing caller).
- Tests: new CTest `pager_tools_pages` (physical key names, chips, filler, focus, mute chip after Control Center, wrap limit, eight reviewed pixel goldens: networks 0x1d245c2f, compose 0x765a92e2, inbox 0xd85d3beb, power 0xbf40ab69, diagnostics 0x7dfa9aea, settings 0x418b4869, SD workspace 0x7cfdb1e5, timer 0xcd69c53e), required in `tools/check_project.py`; `idf_pager_runtime_stub_integration` proves Enter on Home opens a legible violet Networks page and ALT returns. Gallery: nine new `pager-0N-tools-*.png` shots (41 screens). Published website screenshots unchanged.
- v0.1.220 target: clean ESP-IDF 5.5.6 builds, 0 warnings: Pager 891,056 bytes (15 % free), T-Deck Plus 755,760 bytes (28 % free). Full `tools/check_project.py` passes in release, UBSan and ASan profiles (CTest 83/83; backend 238 tests, 3 skipped; tooling 278; JavaScript checks). The published simulator tour was regenerated for the single changed line ("> 1 minute").
- **Finding, not fixed:** the native Pager key map has no physical key for Confirm, Dismiss, Discard, Save draft, Resume draft or View network (letters type text; modifiers are not implemented). Screens that offer them (countdown cancel, compose discard, workspace removal, outbox cancel, history seal) cannot be completed on the device. Recorded in the risk register; the fix needs a key design (for example ALT chords or context keys on screens without text entry).

## v0.1.221 additions

- **ALT chords on the Pager** (fixes the v0.1.220 finding). All 31 Pager keys are taken (26 letters, Enter, ALT, CAPS, Backspace, Space), and letters type text on Compose, Inbox, contacts and history, so single-letter shortcuts cannot work everywhere. ALT is now a modifier (`Binding::modifier`, `input/key_events.hpp`): tapped alone it is Back, performed on release; held, the next key performs its chord (`Binding::chord`) and ALT's release does nothing. Chords (`pager_base_map`): ALT+Enter or ALT + wheel press Confirm, ALT+X Discard, ALT+D Dismiss, ALT+S Save draft, ALT+R Resume draft, ALT+N View network, ALT+E Energy Saver, ALT+Space Screen off. ALT with an unassigned key, or with a wheel turn, is nothing (gate-only edge, `Controller::modifier`), so the SD-erase phrase screen cannot be cancelled by accident. A press that wakes the device acts as no key, ALT included; lost events (`invalidate`) forget a held ALT. Maps without a modifier (test and probe maps) keep Back on press.
- **Keycaps translate every phrase start** (`shell_page::translate`): at the start of a row, after " | " and after "; ", Select → Enter, Back → ALT, Wheel/Select → Wheel or Enter, Confirm → ALT+Enter, Discard → ALT+X, Dismiss → ALT+D, Resume → ALT+R, "Save draft key" → ALT+S, "Save draft shortcut" → "ALT+S: save"; a bare "review" value takes the action's verb ("Discard: review" → "ALT+X: discard"). Whole words only ("Background", "Selected" stay). Compose's hint is now "ALT: pause  ALT+X: discard  ALT+S: save"; a running countdown shows "ALT+Enter: cancel  ALT: keep running".
- **Help relay messages** item on My network (Pager and T-Deck Plus, both from the shared app): violet link icon, ON/OFF chip kept two columns clear of the scroll cue. The published website screenshot `screen-pager-network.png` was regenerated on purpose.
- Tests: new CTest `pager_chords` (raw TCA8418 bytes through the real map: ALT tap on release, repeated press, ALT+Enter and ALT + wheel cancel a countdown without going back, letters still type including chord letters, ALT + unassigned key is nothing, ALT+X opens the discard review, ALT+E toggles Energy Saver, ALT+Space sleeps, a waking ALT is not Back, a wheel turn cancels the tap, a fault forgets the held ALT, plain maps keep Back on press); `pager_tools_pages` gains translation checks and a running-countdown golden 0x43255f04; networks golden 0xea6c858f and compose 0x0e1e2f28 replace v0.1.220's after review. Gallery 42 screens (`pager-10-tools-timer-running`).
- v0.1.221 target: clean ESP-IDF 5.5.6 builds, 0 warnings: Pager 894,352 bytes (15 % free), T-Deck Plus 757,072 bytes (28 % free). Full `tools/check_project.py` passes in release, UBSan and ASan profiles (CTest 84/84; backend 238 tests, 3 skipped; tooling 278; JavaScript checks).

## v0.1.222 additions

- A contact's chat title shows the lock icon instead of the chat bubble when Meshtastic messages to them are private (both keys known); the contact page adds "Private: only they can read your messages" (strong) or "Private once their device answers" (muted). Published chat screenshots (`screen-pager-chat.png`, `screen-deck-chat.png`) regenerated on purpose: only the title icon changed.

## v0.1.223 research findings

Report A07 of research batch MRR-1c44de4c ([intake](../research/batch-1c44-reports-intake.md#finding-dispositions)); recorded proposals, not verified by the receiver, nothing changed yet:

- LILYGO documents the Pager's bottom-left modifier as the "left orange button", not "ALT", and the printed legends vary by revision (A07-F001). Keycaps must match the real key: check a photo of the owner's Pager before renaming "ALT" in hints.
- Two-key chords cannot ghost on the TCA8418 (A07-F003), so ALT chords are electrically sound on the Pager. The T-Deck Plus keyboard cannot report a held ALT (A07-F005); the T-Deck keeps its own keys and needs no chords.
- Back on release adds the key-hold time (about 80 to 150 ms) to every Back (A07-F011); a timed alternative (Back on press unless another key follows quickly) is a candidate.
- Accessibility (ETSI EN 301 549 clause 5.9) asks for a sequential alternative to any simultaneous key action (A07-F010): for example ALT tapped twice opening an actions list, or a sticky ALT.

## v0.1.226 website banner

- The home page "Tap to join" banner had its text flush against the panel's left edge: the site-wide rule `section:not(.hero):not(.metrics){padding:48px 0}` outranks `.profile-banner` padding. Fixed with `.news-banner`, which sets its own padding and border with `!important`, as `.community-banner` already does. Any new full-width `<section>` card needs the same treatment.
- The banner now has an NFC icon tile, a warm "NEW" pill, a 6 px accent stripe (mint → sky → warm), a shorter heading, one lead paragraph, link chips and the button with the experimental note below. It is a single column under 850 px.
- Checked by rendering the home page locally in Chrome at 1600, 1024 and 390 px wide and looking at each.

## Next steps

1. Owner looks at both devices: colours on the real panels, the chips and keycaps at arm's length, and whether the first-start flow (welcome, name, region, LoRa on) is clear without help.
2. Done in v0.1.220: every Device tools screen is legible (from the shell's own frame).
3. Done in v0.1.221: ALT chords give Confirm, Dismiss, Discard, Save draft and Resume draft physical keys, and the keycaps name them. Owner check: are ALT chords comfortable one-handed, and is Back-on-release quick enough?
