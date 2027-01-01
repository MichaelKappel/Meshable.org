# Pager BQ27220 fuel-gauge reader

Status: written before the devices ran (before v200). Its rules hold for the code it describes; where it says that hardware, a driver, a build or an approval is missing, that is from its day. What is true now: [progress](../../../.uai/progress.uai#current-root-milestone); the gauge is read on the owner's Pager.

## Implemented host contract

CAP-04 / G3 incremental implementation, subordinate to G0/G1 physical safety. [LILYGO hardware reference](https://github.com/Xinyuan-LilyGO/LilyGoLib/blob/master/docs/hardware/lilygo-t-lora-pager.md) identifies BQ27220. [TI technical reference manual SLUUBD4A](https://www.ti.com/lit/ug/sluubd4a/sluubd4a.pdf) chapter 2, printed pages 17, 22–25, reviewed 2026-12-04: standard word commands, voltage range 0–6000 mV, signed current, temperature in tenths of Kelvin, time estimates with 65535 unavailable, SOC 0–100, battery presence and operation readiness flags. The [reader](../../../firmware/boards/lilygo/tlora-pager-lr1121/power/fuel_gauge.hpp) accepts a narrow read-only WordReader port; no upstream code imported. It reads status and operation before and after eight measurements. Requires reported battery presence and completed initialization; rejects configuration-update and calibration modes, status changes, I/O errors, invalid SOC/voltage, zero or all-ones temperature, zero full capacity and remaining above full. These latter conservative display filters are local policy, not TI safety limits. No partial snapshot is returned on any failure. Time estimates use optional values; zero is distinct from unavailable. Signed conversion avoids implementation-defined narrowing. Raw status exposes charge-inhibit, shutdown-request and overtemperature flags, not verified electrical protection.

## UI and cross-network acceptance

Use the same gauge service for offline, MeshCore, Meshtastic and switch/recovery states. Future UI must show unknown or stale explicitly, never substitute voltage-derived percent or fake a charging icon. Gauge temperature may be internal, external or host-supplied depending on configuration; do not label it battery temperature without board evidence. Current is signed gauge data; USB presence and charger state require independent charger evidence. Do not infer a safety decision or guaranteed runtime from these samples. Status bracketing is not atomic and cannot detect a reset followed by identical flags, frozen data or every transition. Future caller needs monotonic timestamps, bounded polling, shared I2C arbitration, freshness expiry and measured power cost. Actual gauge identity, configuration, calibration, current sign, scaling and readings must be verified against the exact board and instruments. Capacity/health and low-battery handling require further validation. No gauge writes, calibration commands, charger control, physical I2C transport or embedded diagnostic linkage in this slice. No physical boot until [charger gate](charger-bootstrap.md#remaining-physical-safety-gate).

## Validation

See [fuel gauge proof](../reports/fuel-gauge-proof.md#validation) and [native test](../../../firmware/tests/test_fuel_gauge.cpp). Full hardware destination remains [flagship inventory](../decisions/flagship-capabilities.md#capability-inventory).

Back: [architecture memory](../../../.uai/architecture.uai), [test plan](../../../.uai/test-plan.uai), [ledger](../../../.uai/long-term-memory.uai).

Current 0.1.15: read-only candidate adapter and Shell are integrated; SDK execution and physical measurements remain pending. [Board transport and safety](pager-integration.md#board-transport-and-safety).
