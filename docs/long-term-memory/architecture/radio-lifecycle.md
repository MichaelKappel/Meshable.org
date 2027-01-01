# Radio lifecycle contract — Meshable 0.1.11

Status: written before the devices ran (before v200). Its rules hold for the code it describes; where it says that hardware, a driver, a build or an approval is missing, that is from its day. What is true now: [progress](../../../.uai/progress.uai#current-root-milestone).

## Contract and failure paths

Prior implementation assumed `IProtocol::stop()` always released the radio. A real driver can fail mid-start or fail to confirm release. In the old service there was no way to report the latter. The new [interface](../../../firmware/core/include/dualmesh/messaging.hpp) returns bool from stop and Error from shutdown. It requires idempotent stop even after a failed start. Start success confirms acquisition; start failure makes ownership uncertain until stop confirms release. The [service](../../../firmware/core/src/messaging.cpp) keeps the owning adapter reference on failure and enters release-pending state. No further start or submission is permitted; the queue is preserved. Explicit shutdown retries release. The next activation is a separate deliberate operation after confirmed release. Error::transport is returned for uncertain ownership. A start failure whose cleanup succeeds leaves the service offline, not release-pending. No automatic fallback or retry.

| Situation | Result | Recovery |
|---|---|---|
| Previous stop fails | Offline, release pending; target not started | Explicit checked shutdown |
| Start fails, cleanup succeeds | Offline, no pending release | New explicit activation |
| Partial start and cleanup fails | Offline, release pending | Explicit checked shutdown |
| Release confirmed | Offline, queue unchanged | Explicit activation and pump |

Adapters must outlive the service; destructor attempts shutdown only as best effort. Future board-owned hardware arbitration must independently enforce ownership across service lifetime, failed drivers, reset and electrical faults. This is a cooperative single-owner C++ contract, not a physical interlock. No driver or RF operation is implemented. `online()` refers to an active adapter with no pending release, not network connectivity. `release_pending()` means unconfirmed release, not a guaranteed RF state. Explicitly check shutdown before destroying/replacing a live service. Do not introduce automatic repeated hardware recovery until validated.

## Integration and compatibility

The simulator, [USB diagnostic](../../../firmware/boards/lilygo/tlora-pager-lr1121/bringup/bringup.ino), and native fake implement the new stop signature. Diagnostic version 0.1.11; prior compile receipts become stale because core and sketch hashes changed. No protocol library imported. [Native tests](../../../firmware/tests/test_messaging.cpp) exercise stop failure, partial start, failed cleanup, repeated explicit shutdown, no second activation, no pump, FIFO preservation and recovery. This advances NET-03 at host-contract level only; G6 remains open. The PMIC prototype is unchanged; G0/G1 remain open and no physical boot is allowed.

## Board evidence and unresolved safety

Rechecked [LILYGO hardware reference](https://github.com/Xinyuan-LilyGO/LilyGoLib/blob/master/docs/hardware/lilygo-t-lora-pager.md) and [manufacturer wiki](https://wiki.lilygo.cc/products/t-lora-series/t-lora-pager/). The public board documentation identifies shared I2C on GPIO3 SDA/GPIO2 SCL and BQ25896 at 0x6B, BQ27220 at 0x55, XL9555 at 0x20; shared SPI serves display, SD, NFC and radio. These are reference values, not confirmed wiring for the user's exact revision. The manufacturer retains the under-750 mA recommendation; the prior inhibited candidate remains unchanged. The [quick start](https://wiki.lilygo.cc/products/t-lora-series/t-lora-pager/quick-start.html) lists XPowersLib 0.3.1 in its tested library bundle and Arduino 3.x board support; neither is imported. The linked schematic PDF could not be retrieved for inspection; CE wiring, pre-host charger behavior and exact hardware/recovery remain unresolved. No inferred physical binding or watchdog configuration. See [remaining gate](charger-bootstrap.md#remaining-physical-safety-gate).

Back: [architecture memory](../../../.uai/architecture.uai), [risk memory](../../../.uai/risk-register.uai), [ledger](../../../.uai/long-term-memory.uai).

[Direct fixture and shared dispatch](../reports/direct-fixture-shared-dispatch-proof.md#implemented-contract) adds an explicit same-policy two-network synthetic mode with retained charge/overlap guard across profile epochs; public correlation exact request and ticket. Legacy unencoded diagnostic path and actual native owner remain separate. No real rule or RF authority.

[Outgoing fixture ID custody](../reports/outgoing-fixture-id-custody-proof.md#implemented-contract): outbound public reservations are committed before scheduler capture, separate from incoming replay; intact mounted restart only. No actual TX/production identity or persistent airtime.

[Checked local fixture dispatch and bound ingress](../reports/checked-fixture-dispatch-and-ingress-proof.md#implemented-contract): synchronous local callback only after exact synthetic charge; accepted output, rejected retains charge, uncertain inhibits; bound direct ingress after verified replay commit. No physical radio authority.
