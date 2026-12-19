# Third-party notices and audit status

This is an initial inventory of review obligations, not a complete software bill of materials or a license clearance.

- MeshCore and Meshtastic: planned native integration; verify exact upstream revision, notices, license compatibility, obligations and dependency tree before importing code. No upstream integration or permission is asserted by this notice.
- ESP-IDF and Arduino-ESP32: external toolchain/SDK candidates; consult the exact pinned distributions and component licenses. This archive does not bundle those SDKs.
- Semtech, LILYGO and other vendor documents, original research reports and embedded figures: preserved research evidence, not relicensed by the project software license. Confirm attribution, provenance and redistribution rights before public release.
- Python portal: current requirements file declares no third-party runtime dependencies. Development and build tools may have separate terms.

All upstream copyright notices and license texts must be retained when code is incorporated. Record exact versions and source links in an audited inventory. The root LICENSE does not override independent third-party terms. Private memory, original research, credentials and user data are not implicitly approved for public distribution.

Version 0.1.69 wire envelope work uses independently authored structural parsing based on the published tagged wire-layout references in [wire-envelope proof](docs/long-term-memory/reports/wire-envelope-proof.md#research-disposition). No upstream code, crypto, schemas or dependency was incorporated; exact source/license/dependency review remains a condition for future imports.

Linux host simulator fixture verifier uses installed OpenSSL 3 Crypto API; Apache-2.0 applies to OpenSSL 3.x. No bundled library, target dependency or upstream Meshtastic implementation import. Optional Python cryptography fixture oracle is local development validation only. [Provider and rights evidence](docs/long-term-memory/reports/mt-pki-fixture-ingress-proof.md#research-disposition); provider version mismatch and full release audit remain open.

## LilyGoLib Pager panel initialization values

The in-development `firmware/native-idf/main/pager_panel_startup.hpp` uses
board configuration facts and adapts the ST7796 initialization values from
[the pinned LilyGoLib Pager source](https://github.com/Xinyuan-LilyGO/LilyGoLib/blob/7d81fa3690783fb5f97ae11e1c11b052af63c486/src/LilyGo_LoRa_Pager.cpp).
The original file identifies Lewis He as author and bears the copyright
Copyright (c) 2024 ShenZhen XinYuan Electronic Technology Co., Ltd.
The repository's MIT license at the same revision states:

MIT License

Copyright (c) 2025 Xinyuan-LilyGO Electronics

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
