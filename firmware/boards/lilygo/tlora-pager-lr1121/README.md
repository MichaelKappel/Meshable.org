# First physical target
Board ID: `lilygo-tlora-pager-lr1121`. ESP32-S3 + LR1121. The manufacturer describes 16 MiB flash, 8 MiB PSRAM, 480 × 222 display and shared peripheral SPI. Exact revision and RF initialization remain unverified on the owner's unit.

## Compile-only USB diagnostic
The [bringup sketch](bringup/bringup.ino) runs the actual portable core and flagship application controller once with fake adapters and deliberately unattached SDK-facing power port, then emits a fixed non-identifying PASS or FAIL heartbeat at 115200 baud every two seconds. It does not initialize radio, I2C, storage, display or physical input; it cannot identify the LR1121 variant. Its ESP32-S3, Pager LR1121 build defines, USB CDC compile guards, integration self-test and elapsed-time logic are checked on a host stub; this is not an embedded build or physical test.

On a development computer, install Arduino CLI and the Espressif Arduino ESP32 board package using the procedure below and the [vendor quick start](https://wiki.lilygo.cc/products/t-lora-series/t-lora-pager/quick-start.html). The candidate core is pinned to 3.3.0; record the exact installed version. Use the wrapper, not a direct Verify of the bare sketch: it stages canonical core and board app/power/bus sources as a temporary Arduino library. No third-party library beyond the SDK is needed. Save the compile output and memory report. Do not assume the example partition scheme describes the currently installed firmware.

## Before physical tests
Obtain and verify the exact board revision, matching factory recovery artifact, backup procedure, partition layout and regional configuration. The [vendor factory firmware instructions](https://github.com/Xinyuan-LilyGO/LilyGoLib/blob/master/firmware/README.md) distinguish LR1121 and SX1262. Do not erase, upload or boot the existing diagnostic. Operator approval and recovery alone are insufficient: the [physical safety gate](#physical-safety-gate) also requires verified PMIC initialization. A later test must check heartbeat after reboot and then add one verified peripheral at a time. No flashable build, validated pin assignments, or actual radio driver yet. See [hardware evidence](../../../../docs/long-term-memory/research/hardware.md#evidence-needed).

## Repeatable command-line verification
Install Arduino CLI on your development computer from https://docs.arduino.cc/arduino-cli/installation/ and install Espressif Arduino core 3.3.0 (the exact board menu keys were checked against the tagged [boards definition](https://raw.githubusercontent.com/espressif/arduino-esp32/3.3.0/boards.txt)). From the repository root:

```sh
arduino-cli core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core install esp32:esp32@3.3.0 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
python tools/compile_probe.py --receipt ../dualmesh-compile-receipt.json
```

The core installation commands are optional development-machine setup, not executed by the wrapper. The wrapper checks the installed version and calls only version, core list and compile; it stages the sketch, original C++ core, board power, application and bus sources in a temporary Arduino library, builds in a temporary directory, rejects a missing, empty or over-3-MiB application binary, and discards all binaries by default. The optional receipt is a new JSON file outside the repository containing source hashes, candidate FQBN/core, app size and SHA-256; it is local compile evidence, not a signed release or image validation. Do not share raw compiler logs without redaction. No device needs to be connected. Capture the compiler log privately and redact identifying paths before handoff. The fixed FQBN is a candidate baseline verified against the upstream definition, not an achieved embedded compile. See [Arduino compile reference](https://docs.arduino.cc/arduino-cli/commands-reference/arduino-cli_compile).

The [Arduino library format](https://docs.arduino.cc/arduino-cli/library-specification/) defines recursive compilation and include search under `src/`; the wrapper uses the explicit `--library` option. The board-specific build has not been executed here. Expected serial result after a separately approved future hardware test: `MESHABLE BRINGUP <project version> | INTEGRATION SELF-TEST PASS | RF DISABLED` (version must match the canonical CMake project version); FAIL indicates the synthetic queue/inbox checks failed. Neither message proves RF operation.

## Verify returned build evidence
From the same source checkout, run `python tools/verify_compile_receipt.py ../dualmesh-compile-receipt.json`. This checks the exact SDK/FQBN, schema, source inventory and digests, and non-release flags. It does not prove a compiler actually ran. If you independently retained an application binary, pass `--application /path/to/application.bin` for a local size/hash comparison; that file is not a complete flashing image. Keep it private and do not flash. To retain the application-only output, use `python tools/compile_probe.py --receipt ../meshable-receipt.json --application ../meshable-diagnostic.bin`; verify with `python tools/verify_compile_receipt.py ../meshable-receipt.json --application ../meshable-diagnostic.bin`. Both paths must be new and outside the repository. The wrapper still deletes other temporary build files. Share the receipt and redacted compile log for review, not raw environment dumps or firmware backups.

## Physical safety gate
The existing USB-only diagnostic does not initialize the BQ25896 charger. Do not upload or boot it on a Pager until the exact board revision, safe PMIC initialization/readback (manufacturer battery ceiling 750 mA), fault path and recovery baseline are reviewed and implemented. Compile-only work is still appropriate. See [hardware safety](../../../../docs/long-term-memory/research/pager-evidence-review.md#hardware-safety) and [stage gates](../../../../docs/long-term-memory/architecture/pager-roadmap.md#stage-gates).

Host-only [charger prototype](../../../../docs/long-term-memory/architecture/charger-bootstrap.md#implemented-host-contract) is tested with fake I/O; read-only observation code is now linked, but register configuration is not invoked. [Remaining safety gate](../../../../docs/long-term-memory/architecture/charger-bootstrap.md#remaining-physical-safety-gate) still blocks any physical boot.

[Integration design and safety boundary](../../../../docs/long-term-memory/architecture/pager-integration.md#board-transport-and-safety). The new Wire adapter does not begin I2C or attach in the diagnostic. Do not flash this build. Use `python tools/check_project.py --embedded --evidence-dir /path/to/existing/private-directory` for the complete local + SDK compile-only check.

0.1.21 diagnostic compiles the Energy Saver/frame, runtime, actual RGB565 raster and PCM generator with synthetic sinks, explicit input-event decoder and adapter service; no real LCD, audio, power gating or radio. [Energy acceptance](../../../../docs/long-term-memory/architecture/energy-saver.md#physical-integration-and-acceptance).

See [I/O integration and physical gates](../../../../docs/long-term-memory/architecture/pager-io-integration.md#physical-acceptance-and-next-integration).
