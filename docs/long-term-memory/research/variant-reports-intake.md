# Device variant reports V01–V02

[Durable ledger](../../../.uai/long-term-memory.uai)

Two owner-supplied research reports, received 2026-12-19 with the UAIX "Ingest Report Result(s)" operation (action: integrate-accepted). They are evidence, not authority: every claim below was checked against the pinned primary sources named in [Primary-source checks](#primary-source-checks), and only checked claims are routed to typed owners.

## Exact byte inventory

Originals preserved verbatim in `raw-variants/` (upload-prefix removed from the file name only; bytes unchanged, LF line endings, no BOM). Inline PNG counts describe presence, not review. Checked by `tools/variant_research.py` from `tools/verify_handoff.py`.

| ID | Original | Bytes | Inline PNGs | SHA-256 |
|---|---|---:|---:|---|
| V01 | LILYGO_Pager_Variations_and_Firmware.md | 1071596 | 4 | `c31c3d84d2f7708f3075647aa2d3e5c131542bf4fed0d4a08fc5fed33b9e1ffc` |
| V02 | LILYGO_T-Deck_C___Firmware_Compatibility.md | 879841 | 3 | `f2674fdc29982de6918f2d8cfdb71583cf23e4d9b097aa4ab81d6fd9c4213c5d` |

The operation prompt itself (attachment, 21,586 bytes, SHA-256 `d421618d89aa7facd535191534f4881ba730077a0dc9a632eeff2b4ac7e8f5c9`) is a procedure, not a report, and is not stored. Its guidance URL was not fetched (web access to uaix.org is not on this workspace's allowlist), so formal UAIX live selection and guidance-digest verification were **not run**; the integration below rests on the owner's request in the conversation and existing project policy.

Rights and visibility: owner-supplied, third-party-sourced research with numbered citations; publication rights not independently cleared. Stored alongside the existing H01–H10 originals in the same repository collection; the owner decides whether they are pushed to the public repository.

## Reading coverage

All prose, tables and works-cited headings of both reports were read in full (V01 lines 1–1397, V02 lines 1–1362). Code listings were read for factual parameters (pin maps, TCXO voltages, RF switch tables, probe order), not as candidate code; no report code is used. The seven inline PNGs (V01 lines 1480–1486, V02 lines 1459–1463) were not rendered or reviewed. Citations are bare numbers whose target list was not individually opened.

## Primary-source checks

- Meshtastic firmware `555ebe419135d4f9daab63f62f9188fe95f736a8`: `variants/esp32s3/t-deck/variant.h` (LoRa CS 9, RESET 17, DIO1 45, BUSY 13, DIO2 RF switch, DIO3 TCXO 1.8 V, KB_POWERON 10) and `variants/esp32s3/tlora-pager/variant.h`, `rfswitch.h` (CS 36, RESET 47, DIO1 14, BUSY 48, SX1262 DIO3 TCXO 3.0 V; LR1121 DIO5/DIO6 table).
- LilyGoLib `7d81fa3690783fb5f97ae11e1c11b052af63c486`: `variants/lilygo_tlora_pager/pins_arduino.h` (expander indices 0–12, SD CS 21, NFC CS 39, LoRa pins) and `src/LilyGo_LoRa_Pager.cpp` lines 1506–1514 (LR1121 RF switch: RX = DIO6, TX and TX_HP = DIO5).
- RadioLib `src/modules/SX126x` (opcodes and registers used by `idf_sx1262.hpp`).
- Project files: `firmware/native-idf/sdkconfig.defaults`, `sdkconfig.deck`, `main/idf_lr1121.hpp`, `main/idf_tdeck_plus.hpp`.

## Claim dispositions

| Claim (report, lines) | Disposition | Evidence and owner |
|---|---|---|
| T-Deck Classic/Plus SX1262 on CS 9, RST 17, DIO1 45, BUSY 13; DIO2 RF switch; DIO3 TCXO 1.8 V; peripheral rail on GPIO 10 (V02 27–31, 145–146, 1232) | verified; implemented in v0.1.216 | Meshtastic t-deck variant. [Constraints](../../../.uai/constraints.uai#device-variant-reports-v01-v02) |
| Some T-Deck Classic and Plus units ship without the SX1262 (V02 5) | plausible; not verified | The driver already fails closed (version register must read "SX126"), so such a unit shows LORA ERROR. [Risk register](../../../.uai/risk-register.uai#device-variant-reports-v01-v02) |
| Pager SX1262 editions K257/-01/-02/-03 share the LR1121 radio pins (CS 36, IRQ 14, RST 47, BUSY 48, power expander bit 3), DIO2 switch, DIO3 TCXO 3.0 V (V01 39–54, 65, 171, 1083–1100) | pins and TCXO verified; SKU list not verified; implemented in v0.1.217 | Meshtastic tlora-pager variant, LilyGoLib pins. Owner delegated the decision (2026-12-19); `idf_pager_radio.hpp` selects LR1121 or SX1262. [Next actions](../../../.uai/next-actions.uai#device-variant-reports-v01-v02) |
| LR1121 RF switch: RX = DIO5, TX = DIO6 (V01 67, code 1048–1060) | **rejected** (swapped) | LilyGoLib and Meshtastic both give RX = DIO6, TX/TX_HP = DIO5, which `idf_lr1121.hpp` already uses. Do not change the driver on this report's authority. [Risk register](../../../.uai/risk-register.uai#device-variant-reports-v01-v02) |
| Pager PSRAM is quad (QSPI); T-Deck Plus module is octal (ESP32-S3FN16R8) (V01 193–203, V02 5) | already represented | `sdkconfig.defaults` sets `CONFIG_SPIRAM_MODE_QUAD`, `sdkconfig.deck` sets `CONFIG_SPIRAM_MODE_OCT`; both target builds pass. |
| XL9555 linear indices: KB_EN 8, GPIO_EN 9, SD_DET 10, SD_PULLEN 11, SD_EN 12; port-and-bit labels in vendor Markdown are misleading (V01 155–181) | verified; already represented | LilyGoLib `pins_arduino.h`. Existing Pager board code uses linear indices. |
| BQ25896 defaults to 2048 mA and its watchdog restores defaults; keep charge current at or below 750 mA (V01 231–240) | already represented | Pager charges at 640 mA with periodic re-verification since v0.1.211 ([code quality review](../reports/code-quality-review.md#3-findings)). Report's 704 mA figure is a proposal only. |
| Hold every unused SPI chip select high before bus init; serialise shared-bus access (V01 205–220, 437; V02 635, 1347) | already represented | T-Deck session drives CS 9, 12 and 39 high before `spi_bus_initialize`; ESP-IDF device locking serialises transactions in the owning task. |
| SX1262: standby before loading the TX buffer; reject RX_DONE with CRC or header error (V01 1179) | verified against RadioLib; implemented | `idf_sx1262.hpp` `transmit()` and `poll()`. |
| RadioLib SX126x chip search retries up to ten resets with long waits (V01 808) | informational | Not applicable: Meshable's driver reads the version register once with bounded BUSY waits. |
| T-Vibe-Pager reuses GPIO 47/48 and expander bit 3 for WS2812 LEDs (V01 93–114) | not verified | No Meshable build targets it; listed as an open question in [next actions](../../../.uai/next-actions.uai#device-variant-reports-v01-v02). |
| T-Deck Pro, Pro V1.1 and MAX use different buses, radio pins (CS 3, RST 4, DIO1 5, BUSY 6), chargers and display (V02 59–155) | not verified; out of scope | Meshable builds only the T-Deck Plus image; the catalog already warns that Pro and MAX are different boards. |
| T-Deck V2 has no published pin map (V02 157–165) | informational | No action. |
| Pager download-mode buttons and 0x0 merged-image offset (V01 1370–1388) | already represented | Recovery pages and installer. |

## Integration record

- Owners changed: [constraints](../../../.uai/constraints.uai#device-variant-reports-v01-v02), [risk register](../../../.uai/risk-register.uai#device-variant-reports-v01-v02), [next actions](../../../.uai/next-actions.uai#device-variant-reports-v01-v02), [test plan](../../../.uai/test-plan.uai#device-variant-reports-v01-v02), progress, and the long-term ledger pointer for this file.
- Website: support text now says that a T-Deck sold without its LoRa module shows LORA ERROR.
- Not adopted: report code, PlatformIO layouts, NVS radio caching, LovyanGFX, and every unverified SKU, price or community-issue claim.
