# Shared UI foundation (v0.1.214)

Back: [durable pointer ledger](../../../.uai/long-term-memory.uai).

First software round of the owner's UI/UX overhaul. Built from the [UI/UX research intake](../research/ui-research-intake.md#owner-routes) and the owner's answers of 2026-12-19: **one legible size, about 8 rows on the Pager**, and **T-Deck Plus SD setup moved from a long press to a menu item**. The reading-distance question was not answered; this round assumes 35 cm (typical handheld reading). Not yet verified on hardware.

## What exists now

All portable, no board code, in `firmware/core/include/meshable/ui/`:

- `theme.hpp`: semantic roles (`text`, `strong`, `muted`, `warn`, `title`, `saver`, `focus`, `edit`, `hint`) and the shipped `night` theme. Screens choose a role; only the theme picks colours. State is never colour-only: focus adds a rail and border, edit inverts the row, warnings keep their words or "!". The theme values are the ones both devices already used. Computed sRGB contrast of every role's ink on its fill is at least 7.98:1.
- `font.hpp` and `font_spleen_12x24.hpp`: fixed-cell fonts. `compact` is the original 5×7 alphabet drawn 1×2 in 8×16 cells (exact old pixels). `legible` is Spleen 12×24 (BSD-2-Clause, generated unchanged by `tools/ui_font.py` from a pinned BDF; notice in `THIRD_PARTY_NOTICES.md`): 15 px capitals with 2 px stems. Every glyph has the same advance, so digits line up.
- `render.hpp`: one row renderer for every device and three tiers. `pager_compact` 60×13 at 8×16 (the shell today), `pager_legible` 40×8 at 12×27 (3 px leading), `deck` 40×15 at 8×16. Rows are painted in strips; a focused row's leading `>` becomes the rail.
- `qr.hpp`, `qr_rows.hpp` (v0.1.249): QR codes, and a code cut into text rows (`Role::code`) so that both devices paint it like any other rows; a page with `code` set shows it below its title.
- `page.hpp`: a screen described once as title, body, up to two pinned footers and a key hint. `layout()` fits it to a device's row count: spacing lines (`gap()`) go first, then the body scrolls so the focused line, or the newest line, stays visible; `^` and `v` in the last column mark hidden lines. `pack_bottom` keeps short conversations next to the draft.

## Devices

- **Pager.** Bluetooth contacts render through the legible tier: the app lays out 8 rows; the runtime puts the app title on the left of the title band with the battery badge right-aligned (an urgent power word such as CHARGE FAULT replaces it; SAVER is added and the band turns amber while Energy Saver is on). `IdfPagerRuntime::shown()` exposes what the panel shows; `frame()` stays the shell's own frame. The Presenter repaints fully on every tier change. The rest of the Pager shell still uses the compact tier and is pixel-identical to v0.1.213 (checked over 104 rows with every printable character, focus and the saver header; the only difference is a saver header that is also focused, which the shell never produces).
- **T-Deck Plus.** Draws through the shared renderer with real roles (title band, focus rail, hint and warning rows). This fixes a v0.1.213 bug: its own loop masked glyph columns with `16>>sx` for columns 1–5, so every letter lost its leftmost column (an "H" showed only its right stem). SD profile setup is now a **Set up SD card** item in the home list, shown only while an SD card without a profile is inserted; the 1.2 s trackball hold is gone, so a click acts at once instead of waiting to see if it becomes a hold.
- **Bluetooth contacts app.** Every view builds a `ui::Page` with explicit roles; focus is set by the app, never inferred from text. Order changed where it helps a glance: contact actions come before details, settings before explanations. Up/Down scroll text views (settings comparison, remove, pairing messages) one line per press, clamped so there is nothing to unwind. The settings comparison is pinned to its question and legal notice; Up reveals the network details. A second optional list item (`set_extra2`) hands control back to the host.

## Legibility (calculated, not measured)

Pager 227 PPI: legible capitals are 1.68 mm, about 16.5 arcmin at 35 cm and 14.4 at 40 cm, against the cited 16 arcmin floor and 20–22 comfort level. The interim font was 13.5 arcmin at 40 cm. Letter width grew from 0.56 mm to about 1.1 mm and vertical strokes from 1 to 2 px. A larger option (about 18 px capitals, 34 columns) is a tier change if hardware reading shows it is needed.

## Touch pattern (owner direction, 2026-12-22)

Owner, after tapping USA/Canada on the T-Deck Plus and getting EU: "We need to highlight choices on the first click and do action on the second click of the same element. This should be the general strategy for touch not just this one screen." Every touch screen follows it, from v0.1.237:

- A first tap on an element only highlights it: the focus moves there, exactly as the trackball would move it. Nothing is chosen, opened, sent or changed.
- A second tap on the highlighted element acts, like a trackball click or Enter.
- A tap on a different element moves the highlight there instead. A tap on something that cannot be highlighted (title, hint, text) changes nothing.
- The device says what happens next: the T-Deck Plus bottom row shows "Tap again to choose" for 6 s after a tap that only highlighted.
- Swipes only scroll. Trackball, wheel and keys keep their one-step behaviour.

All app screens get this from one place, `contacts::tap` in [touch.hpp](../../../firmware/core/include/meshable/contacts/touch.hpp) (it returns `TapResult::moved` or `selected`). New touch screens must route taps through it, or follow the same two-step rule, rather than act on the first touch. Taps also use where the finger was last, not its first report, which on the GT911 can still carry the previous touch.

## T-Deck Plus touch (v0.1.230)

The owner reported on 2026-12-21 that the T-Deck Plus screen did not respond to touch: no touch driver existed (the catalog said "touch and GNSS are inactive"). [touch.hpp](../../../firmware/core/include/meshable/contacts/touch.hpp) recognises taps (at most 12 px of movement, at most 700 ms) and vertical swipes (24 px or more, one list step per 16 px row, at most 8). A finger whose lift is never reported is released after 250 ms without reports. A tap on a row moves the app's focus there with the same up/down keys the trackball sends, then selects; a row the focus cannot reach (title, hint, text) undoes those steps. A touch that wakes the dark screen is not acted on. [idf_tdeck_plus.hpp](../../../firmware/native-idf/main/idf_tdeck_plus.hpp) polls a GT911 at 0x5D (or 0x14) on the keyboard's I2C bus, identified by product ID "911" at 0x8140, reading status 0x814E and point 1 at 0x814F, then clearing status. Orientation comes from LilyGO's T-Deck Touchpad example (`setMaxCoordinates(320, 240)`, `setSwapXY(true)`, `setMirrorXY(false, true)`) and SensorLib's `updateXY` order (swap, then mirror), for the same display rotation (MADCTL 0x60): screen x = raw y, screen y = 240 - raw x. The boot log names the panel (`Touch panel: GT911 at 0x5D`) and each tap's row. Not yet checked on a real panel: if taps land on the wrong row, the mirror is the first suspect.

### v0.1.231: touch did not respond on the real panel

On 2026-12-21 the owner installed the host-built v0.1.230 on the T-Deck Plus and reported "no taps didn't work", with no boot log or wake test. Unknown whether the GT911 was not found or taps mapped to non-item rows (undone silently). Compared with LilyGO's Touchpad and UnitTest examples and SensorLib `TouchDrvGT911` (cloned): our address, product ID check and registers matched, but SensorLib retries the product ID three times per address and reads points whenever the 0x814E count is 1..5 without requiring the ready bit. v0.1.231 does the same, keeps both address handles and looks again every 2 s for 20 s after start (the panel may answer late; `Touch panel: none found` is logged only after that). It also shows on the bottom row, for 6 s after each report, what touch saw: `Touch x,y row r (raw rx,ry)`. A recent touch takes precedence over the SD notice, keyboard and trackball problems still come first, and `Touch panel not found` is shown for the first minute if the panel never answered. The owner can read the cause off the screen: no line means no panel; wrong row numbers mean a wrong mapping.

## Tests

- `test_ui` (ctest `ui_foundation`, required on Linux): font identity, the T-Deck column regression, focus and edit drawing, strip-versus-row equality, role contrast, layout rules, and five screenshot goldens of real contacts screens (Pager home, pairing code, settings comparison, chat; T-Deck home) with text assertions. `MESHABLE_SCREENSHOTS=<dir> ./test_ui` writes each screenshot as a PPM for review. A golden changes only on purpose: review the image, then update its hash in `test_ui.cpp`.
- `test_idf_pager_runtime`: the Bluetooth scenario checks the tier switch, 8 rows, title band, saver title and hint row, and that a legible paint completes and lights the panel.
- Existing contacts (197 checks), T-Deck and Pager I/O tests pass unchanged apart from the version string.

## Kept

Strip painting with input sampled between strips (U03-SAMPLING), the wake-only first input (U03-WAKE), interrupt handlers that only count (U03-ISR), and physical controls for every task (U03-PHYSICAL).

## Next steps

v0.1.218 adds colour by section, chips, keycaps, avatars, bubbles, icons and Spleen 8×16 on the T-Deck and Pager device tools: see the [visual language record](visual-language.md#elements).


1. Owner checks on hardware: Bluetooth contacts on the Pager at normal reading distance, the T-Deck Plus letters and focus rail, and whether switching into or out of contacts shows a visible tear (U03-TEAR).
2. Move the Pager shell to the legible tier screen by screen, Home first, as `ui::Page` views; update the published manual examples alongside, since `tools/check_manual_examples.py` runs them against the simulator.
3. Then the interaction items: Navigate/Edit for every editable value, per-context key tables, flat state-gated menus and digit-cursor numeric entry.
