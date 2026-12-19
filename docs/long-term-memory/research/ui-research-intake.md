# December 19 UI/UX research intake

Back: [durable pointer ledger](../../../.uai/long-term-memory.uai).

Owner context for this intake: the owner is deep-diving into overhauling Meshable's UI/UX so it becomes the best interface of its kind. These three reports are the research input. Intake integrates findings into owning records; it does not adopt designs, change firmware or website code, add dependencies, publish or deploy. At intake the software version stayed 0.1.213 (memory-only maintenance); the first overhaul round later shipped as 0.1.214.

## Exact original inventory

Received 2026-12-19 as chat attachments. Retained once here under the names below; bytes are identical to the received files. Research is intentionally public by owner policy; third-party rights review of embedded figures and citations remains pending. No source code is imported from these reports.

| ID | Original | Bytes | Heading spans | Inline images | SHA256 |
|---|---|---:|---:|---:|---|
| U01 | [Small_Embedded_Screen_Best_Practices.md](raw-ui/Small_Embedded_Screen_Best_Practices.md) | 736050 | 31 | 8 | `fb7e949d8a7f2764ad02b3b543c0e1eb3e7dd8f6171d2be4c9d64f24588fd6c6` |
| U02 | [Adaptive_Embedded_Display_UI_UX.md](raw-ui/Adaptive_Embedded_Display_UI_UX.md) | 607081 | 24 | 8 | `db7ba8e9e80cfe1e9c4631bbf4e254a60c95a42277ce73df3a453d412734de8c` |
| U03 | [Small_Display_Firmware_UI_UX.md](raw-ui/Small_Display_Firmware_UI_UX.md) | 675589 | 24 | 17 | `fb5d015c3b14444246b2b74d8853aa7320d2dfd8441be5613a8d4e09afa4ef88` |

Received names: U01 `1575094b-Small_Embedded_Screen_Best_Practices.md`, U02 `b9f22487-Adaptive_Embedded_Display_UI_UX.md`, U03 `487e264e-Small_Display_Firmware_UI_UX.md` (upload prefix removed). Report titles: U01 "Engineering Best Practices for Small Embedded Device Screens"; U02 "UI/UX and User Architecture for Embedded Displays Across Heterogeneous Screen Sizes and Controls"; U03 "Designing Outstanding Small-Display Firmware UI/UX Across Heterogeneous Screens and Inputs".

Instruction source: UAIX "Ingest Report Result(s)" prompt, action integrate-accepted, received as `2f0d7f79-attachment.txt` (21703 bytes, SHA-256 `d24d635b91cf4303f83c3da56f46f55a27717b7d93029ad28e1d872631bad24e`, CRLF). It is an instruction, not a report, so it is not retained here. Its pinned guidance was fetched read-only and matched its pins: `ingest-report-results.txt` 18753 bytes, SHA-256 `af60c92a1df20be99c98d7dc43a87339fec942176470b282d9c3273d951922eb`; `memory-setup-contract.json` 469680 bytes, SHA-256 `83cc83844a7c93fbd0fd6c2c1051b5790c320d50d512a7cfcbd742c7fef4fc5d`. Nothing was uploaded to UAIX.

## Coverage and review boundaries

All three files are UTF-8 without BOM and use LF line endings. The [heading span ledger](ui-research-sections.txt) (79 spans) and [embedded image ledger](ui-research-figures.txt) (33 PNGs) are structural indexes recomputed by `tools/ui_research.py`; they are not proof of review.

- Read in full: every body section of U01 (about 65,000 characters of body text), U02 and U03. Works-cited lists (240, 248 and 189 entries) were scanned for scope only; no cited source was opened or verified. Citation markers are opaque numbers.
- Figures: all 33 decoded and viewed at overview scale: 15 charts or diagrams and 18 small formula images. Chart values were not checked against their sources. Several charts are report-authored models (KLM-GOMS task times, tearing speed ratios, modeled contrast), not measurements.
- Evidence quality: the reports synthesize standards summaries, vendor documentation, vendor case studies and blogs. U03 says itself that no same-hardware, cross-framework benchmark exists. Numbers are treated as report claims unless recomputed below.
- Report-embedded instructions: none were acted on; report text is data.
- Secret-pattern screening: one hit in U01, inside the base64 data of image 3 (line 472). It is a pattern collision in PNG bytes, not a credential, and is excepted by exact file, line and match digests in `tools/ui_research.py`. U02 and U03 have no hits.

## Derived applicability calculations

These apply the reports' formulas to Meshable's recorded hardware and current code. They are calculations, not measurements. Inputs: Pager 2.33-inch 480×222 IPS ST7796 and T-Deck Plus 2.8-inch 320×240 IPS ST7789 (diagonals from the project's retained hardware research, not measured here); interim font is a 5×7 glyph drawn one pixel wide and two pixels high in 8×16 cells on both devices (cap height 14 px, stroke 1 px); palette from `display/raster.hpp`; both panels on 20 MHz SPI in current firmware.

| Check | Pager | T-Deck Plus | Reading |
|---|---|---|---|
| Pixel density and pitch | 227.0 PPI, 0.112 mm | 142.9 PPI, 0.178 mm | From diagonal and resolution |
| Interim glyph size | cap 1.57 mm, width 0.56 mm, stroke 0.11 mm | cap 2.49 mm, width 0.89 mm, stroke 0.18 mm | Pager glyph is very narrow and thin |
| Visual angle at 30 / 35 / 40 cm | 18.0′ / 15.4′ / 13.5′ | 28.5′ / 24.4′ / 21.4′ | Reports cite 16′ minimum, 20–22′ comfortable (ISO 9241-303 as summarized) |
| Font size needed for 16′ at 35 / 40 cm | about 21 / 24 px | about 13 / 15 px | Cap height taken as 70 % of font size, as in the reports |
| Font size needed for 22′ at 40 cm | about 33 px | about 21 px | Comfort target |
| Contrast of current palette pairs | 7.98:1 (muted on background) to 16.70:1 (foreground on background); accent on header 10.14:1 | same palette | WCAG sRGB formula; panel gamma, viewing angle and sunlight not modelled |
| Full-frame SPI write time at 20 MHz, 70 % efficiency | 121.8 ms | 87.8 ms | U03 model |
| Tearing speed ratio α at an assumed 60 Hz panel refresh | 0.137 | 0.190 | Below 0.5: full-screen writes cannot be tear-free; panel refresh rate not read from hardware |
| One 16 px text row write | 8.78 ms | 5.85 ms | Both firmwares already redraw only changed rows |
| Landscape orientation | MADCTL 0xE8 (row/column exchange) | MADCTL 0x60 (row/column exchange) | U03 diagonal-tearing case applies to both; not yet observed |

Conclusion: colour contrast is not the limiting factor. On the Pager, glyph size is: the interim font falls below the cited 16′ floor beyond about 33 cm. This agrees with the existing R01-ACCESS note (about 24 px at 40 cm). The T-Deck Plus interim font meets the floor at normal distances but uses the same thin, narrow glyph.

## Review dispositions

Already represented and corroborated, no new route: Gray-code detent decoding that cancels jitter (implemented `input/quadrature.hpp`); dirty-row redraw (Pager row cache with strip painting, T-Deck changed-row redraw); no colour-only state and a non-colour focus rail, border and fill (R01-ACCESS, R01-FOCUS); explicit send review and Cancel-first destructive reviews (N01-Q03, network controls); fixed-width digits (the current monospace font); about 24 px type at 40 cm (R01-ACCESS); e-paper refresh policy for possible future e-paper devices (H03-S013); LVGL as an unimported candidate (N01-Q04).

Not applicable to current devices, recorded only: millimetre touch-target sizing, PCAP stack design and two-tap resistive activation (Meshable has no touch input; T-Deck Plus touch is unsupported); circular-display geometry and bezel occlusion (no round targets); OLED and AMOLED burn-in and on-pixel-ratio limits (both panels are IPS LCD; revisit for H04-S016 wearables); optical bonding and anti-reflective coatings (fixed vendor hardware); 1-bit LVGL and RGB565 dithering pitfalls (no gradients drawn); medical, industrial and public-terminal standards (IEC 60601-1-8, ISA-101, IEC 62366-1, EAA), whose transferable principle of redundant cues is already in R01-ACCESS; large-HMI and external-SDRAM tiers; ambient-light auto-dimming (no light sensor established on either board).

Conflicts recorded for owner review at intake, both since resolved (below): U02-SMALLTEXT (N01-Q01's 14 px metadata candidate is far below the cited floor); U03-LONGPRESS (the T-Deck Plus notes view overloaded the trackball click with a 1.2 s long press).

Integrated: 31 routes in 6 owning records, below. At intake: four restated existing project rules (accepted-direction), five needed hardware evidence or an owner decision (open), 20 were proposals and two were conflicts. After the owner decisions below: 12 accepted-direction, 5 open, 14 proposals, no conflicts. No remaining proposal is adopted.

## Owner decisions after intake (2026-12-19)

Asked once before building, the owner chose one legible size with about 8 rows on the Pager (U03-DENSITY, resolving U02-SMALLTEXT) and moving T-Deck Plus SD setup from the long press to a menu item (U03-LONGPRESS). The reading-distance question (U03-DISTANCE) was not answered; v0.1.214 assumes 35 cm and it stays open. The first overhaul round then built the foundations (U01-TYPE, U02-TOKENS, U03-FOCUSEDIT, U03-TIERS, U03-SIL); see the [UI foundation](../architecture/ui-foundation.md#what-exists-now). Those eight routes are now accepted-direction.

## Owner routes

| Route | Owner | Status | Original |
|---|---|---|---|
| U03-LEGIBILITY | [style](../../../.uai/style.uai#uiux-research-intake) | open | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#1-anchor-every-metric-to-physical-reality-not-pixels) |
| U01-TYPE | [style](../../../.uai/style.uai#uiux-research-intake) | accepted-direction | [U01](raw-ui/Small_Embedded_Screen_Best_Practices.md#visual-angle-typography-pixel-snapping-and-small-iconography) |
| U02-SMALLTEXT | [style](../../../.uai/style.uai#uiux-research-intake) | accepted-direction | [U02](raw-ui/Adaptive_Embedded_Display_UI_UX.md#visual-angle-typography-and-millimeter-based-touch-targets) |
| U03-DENSITY | [style](../../../.uai/style.uai#uiux-research-intake) | accepted-direction | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#responsive-layout-mechanics-smallest-screen-first-and-constraint-engines) |
| U02-TOKENS | [style](../../../.uai/style.uai#uiux-research-intake) | accepted-direction | [U02](raw-ui/Adaptive_Embedded_Display_UI_UX.md#shared-design-tokens-separate-interaction-layers-and-companion-offloading) |
| U03-FOCUSEDIT | [style](../../../.uai/style.uai#uiux-research-intake) | accepted-direction | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#three-layer-semantic-input-pipeline) |
| U01-GLANCE | [style](../../../.uai/style.uai#uiux-research-intake) | proposal | [U01](raw-ui/Small_Embedded_Screen_Best_Practices.md#glanceable-information-architecture-and-circular-layouts) |
| U03-MENU | [style](../../../.uai/style.uai#uiux-research-intake) | proposal | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#flat-glanceable-information-architecture) |
| U02-CONFIRM | [style](../../../.uai/style.uai#uiux-research-intake) | proposal | [U02](raw-ui/Adaptive_Embedded_Display_UI_UX.md#bezel-soft-keys-focus-models-menu-depth-and-preventing-mode-errors) |
| U03-SOFTKEY | [style](../../../.uai/style.uai#uiux-research-intake) | proposal | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#quantitative-interaction-latency-menu-breadth-and-numeric-entry) |
| U03-LONGPRESS | [style](../../../.uai/style.uai#uiux-research-intake) | accepted-direction | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#quantitative-interaction-latency-menu-breadth-and-numeric-entry) |
| U03-NUMERIC | [style](../../../.uai/style.uai#uiux-research-intake) | proposal | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#quantitative-interaction-latency-menu-breadth-and-numeric-entry) |
| U03-OVERFLOW | [style](../../../.uai/style.uai#uiux-research-intake) | proposal | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#typography-live-telemetry-and-overflow-policies) |
| U03-FEEDBACK | [style](../../../.uai/style.uai#uiux-research-intake) | proposal | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#multimodal-haptic-and-audio-feedback) |
| U03-WAKE | [constraints](../../../.uai/constraints.uai#uiux-research-intake) | accepted-direction | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#quantitative-interaction-latency-menu-breadth-and-numeric-entry) |
| U03-ISR | [constraints](../../../.uai/constraints.uai#uiux-research-intake) | accepted-direction | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#clean-separation-of-firmware-state-and-presentation) |
| U03-SAMPLING | [constraints](../../../.uai/constraints.uai#uiux-research-intake) | accepted-direction | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#three-layer-semantic-input-pipeline) |
| U03-PHYSICAL | [constraints](../../../.uai/constraints.uai#uiux-research-intake) | accepted-direction | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#hybrid-touch-and-physical-control-coexistence) |
| U01-FLICKER | [constraints](../../../.uai/constraints.uai#uiux-research-intake) | open | [U01](raw-ui/Small_Embedded_Screen_Best_Practices.md#backlight-dimming-and-ieee-1789-2015-flicker-safety) |
| U03-I18N | [constraints](../../../.uai/constraints.uai#uiux-research-intake) | proposal | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#localization-i18nl10n-under-tight-pixel-and-flash-budgets) |
| U03-TIERS | [architecture](../../../.uai/architecture.uai#uiux-research-intake) | accepted-direction | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#2-multi-screen-architecture-when-to-unify-when-to-tier-and-how-to-adapt) |
| U03-INPUT | [architecture](../../../.uai/architecture.uai#uiux-research-intake) | proposal | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#three-layer-semantic-input-pipeline) |
| U02-STATE | [architecture](../../../.uai/architecture.uai#uiux-research-intake) | proposal | [U02](raw-ui/Adaptive_Embedded_Display_UI_UX.md#decoupling-firmware-state-machines-from-presentation-layers) |
| U03-TEAR | [architecture](../../../.uai/architecture.uai#uiux-research-intake) | open | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#bus-tearing-physics-and-the-portrait-to-landscape-rotation-trap) |
| U01-FLUSH | [architecture](../../../.uai/architecture.uai#uiux-research-intake) | proposal | [U01](raw-ui/Small_Embedded_Screen_Best_Practices.md#eliminating-screen-tearing-synchronization-physics) |
| U03-FRAMEWORK | [stack](../../../.uai/stack.uai#uiux-research-intake) | proposal | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#rendering-modes-and-embedded-gui-stack-selection) |
| U03-SIL | [test-plan](../../../.uai/test-plan.uai#uiux-research-intake) | accepted-direction | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#multi-target-simulation-headless-ci-and-the-physical-testing-mandate) |
| U02-HIL | [test-plan](../../../.uai/test-plan.uai#uiux-research-intake) | proposal | [U02](raw-ui/Adaptive_Embedded_Display_UI_UX.md#bridging-the-simulator-gap-hardware-in-the-loop-and-occlusion-testing) |
| U01-SIGNOFF | [test-plan](../../../.uai/test-plan.uai#uiux-research-intake) | proposal | [U01](raw-ui/Small_Embedded_Screen_Best_Practices.md#pre-production-small-screen-sign-off-checklist) |
| U03-DISTANCE | [open-questions](../../../.uai/open-questions.uai#uiux-research-intake) | open | [U03](raw-ui/Small_Display_Firmware_UI_UX.md#1-anchor-every-metric-to-physical-reality-not-pixels) |
| U01-PANEL | [open-questions](../../../.uai/open-questions.uai#uiux-research-intake) | open | [U01](raw-ui/Small_Embedded_Screen_Best_Practices.md#interface-selection-and-real-world-bandwidth-ceilings) |

## Overhaul proposal (not adopted)

A suggested order for the owner's overhaul, built from the routes above. Nothing here is approved or scheduled until the owner says so.

1. Owner decisions: design viewing distance and posture (U03-DISTANCE), how many text rows the Pager keeps versus type size (U03-DENSITY), and how to resolve the two conflicts.
2. Foundations: legible bitmap font with fixed-width digits (U01-TYPE), semantic colour and state tokens (U02-TOKENS), per-device layout tiers over one shared model (U03-TIERS, U02-STATE), and a host screenshot harness with text assertions (U03-SIL).
3. Interaction: separate Navigate and Edit states (U03-FOCUSEDIT), per-context key tables (U03-INPUT), flat state-gated menus (U03-MENU), softkey hints bound to physical keys (U03-SOFTKEY), digit-cursor numeric entry (U03-NUMERIC), glanceable Home (U01-GLANCE).
4. Hardware evidence: tearing observation and TE routing (U03-TEAR, U01-PANEL), backlight modulation (U01-FLICKER), input-to-photon latency (U02-HIL), physical sign-off (U01-SIGNOFF).

## Authority boundaries

This intake changed only research retention, its verifier and memory records. It did not change firmware, website, schemas, dependencies, installer, deployment, accounts or permissions; it did not publish, push or upload. Accepted-direction routes restate existing project rules; proposals and conflicts need an owner decision before implementation.
