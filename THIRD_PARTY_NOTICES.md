# Third-party notices and audit status

This is an initial inventory of review obligations, not a complete software bill of materials or a license clearance.

- MeshCore and Meshtastic: planned native integration; verify exact upstream revision, notices, license compatibility, obligations and dependency tree before importing code. No upstream integration or permission is asserted by this notice.
- ESP-IDF and Arduino-ESP32: external toolchain/SDK candidates; consult the exact pinned distributions and component licenses. This archive does not bundle those SDKs.
- Semtech, LILYGO and other vendor documents, original research reports and embedded figures: preserved research evidence, not relicensed by the project software license. Confirm attribution, provenance and redistribution rights before public release.
- Python portal: current requirements file declares no third-party runtime dependencies. Development and build tools may have separate terms.

All upstream copyright notices and license texts must be retained when code is incorporated. Record exact versions and source links in an audited inventory. The root LICENSE does not override independent third-party terms. Private memory, original research, credentials and user data are not implicitly approved for public distribution.

Version 0.1.69 wire envelope work uses independently authored structural parsing based on the published tagged wire-layout references in [wire-envelope proof](docs/long-term-memory/reports/wire-envelope-proof.md#research-disposition). No upstream code, crypto, schemas or dependency was incorporated; exact source/license/dependency review remains a condition for future imports.

Linux host simulator fixture verifier uses installed OpenSSL 3 Crypto API; Apache-2.0 applies to OpenSSL 3.x. No bundled library, target dependency or upstream Meshtastic implementation import. Optional Python cryptography fixture oracle is local development validation only. [Provider and rights evidence](docs/long-term-memory/reports/mt-pki-fixture-ingress-proof.md#research-disposition); provider version mismatch and full release audit remain open.

## Natural Earth map data

The maps of the continents in `backend/continents` are drawn by
`tools/make_continents.py` from Natural Earth vector data, version 5, scale
1:10 million (https://www.naturalearthdata.com, files of
https://github.com/nvkelso/natural-earth-vector). Natural Earth is in the
public domain; its terms ask for no permission and no credit. The words on the
maps are set in the Inter font (see below).

## The tracker's program, `backend/app/static/meshable-t1000e.uf2`

From 0.1.264 this file for the SenseCAP T1000-E contains NimBLE with tinycrypt
(h2zero/NimBLE-Arduino, Apache-2.0 and BSD-3-Clause), the FreeRTOS kernel (MIT),
register definitions of nrfx (BSD-3-Clause) and CMSIS (Apache-2.0), TinyUSB (MIT)
and the libraries of the GNU Arm toolchain. The exact commits are in
`tools/build_tracker.py`, which fetches them; their sources are not in this
archive. All terms go with the file as `backend/app/static/t1000e-licenses.txt`.
Pin assignments and start values of the board's parts were compared with the
board files of Meshtastic and MeshCore; no code of theirs is in it. The emulator
Renode (MIT) is used for tests and not distributed; `tools/tracker_board/board.repl`
is adapted from its description of the nRF52840.

## Map data of OpenStreetMap, loaded by the user (none distributed here)

From 0.1.255 the page `/maps`, and from 0.1.259 a device, load vector tiles from
OpenFreeMap (https://openfreemap.org) when their user asks for it. The data is
© OpenStreetMap contributors, under the Open Database License
(https://www.openstreetmap.org/copyright); the layout of the tiles is
OpenMapTiles (https://www.openmaptiles.org, credit "© OpenMapTiles"). Every
picture of such a map on a device carries both credits. No such data is in this
archive: the town in the tests and pictures is invented by
`firmware/tests/street_town.hpp`.

## LilyGoLib Pager panel initialization values

The in-development `firmware/native-idf/main/pager_panel_startup.hpp` and
`panel_commands.hpp` beside it use
board configuration facts and adapt the ST7796 initialization values from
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

## Apache Mynewt NimBLE (Bluetooth LE host, linked into firmware images)

From 0.1.213 the Pager and T-Deck Plus firmware images link the NimBLE
Bluetooth LE host distributed with ESP-IDF v5.5.6
(`components/bt/host/nimble/nimble`, revision
71a1fd7bfd0654c6d174cc3f9cb007864f767cbc), licensed under the Apache
License, Version 2.0, together with the ESP32-S3 Bluetooth controller library
supplied by ESP-IDF under Espressif's terms. Meshable calls the NimBLE API and
does not copy or modify its source. The NimBLE NOTICE file states:

    Apache Mynewt NimBLE
    Copyright 2015-2022 The Apache Software Foundation
    Modifications Copyright 2017-2022 Espressif Systems (Shanghai) CO., LTD.

    This product includes software developed at
    The Apache Software Foundation (http://www.apache.org/).

    Portions of this software were developed at
    Runtime Inc, copyright 2015.

Anyone redistributing a firmware image must keep this notice and provide the
Apache License 2.0 text (https://www.apache.org/licenses/LICENSE-2.0).

## esptool-js 0.7.1 (USB install tool, served by the website)

From 0.1.244 the website serves its own copy of the USB install tool instead of
loading it from a third-party CDN: `backend/app/static/esptool-js-0-7-1.js` is
the unmodified `bundle.js` of the npm package esptool-js 0.7.1
(https://github.com/espressif/esptool-js), Espressif Systems (Shanghai) CO LTD,
Apache License 2.0. It contains pako 2.1.0 (MIT and Zlib) and atob-lite 2.0.0
(MIT). SHA-256
`d6a4b0b7c9b747a7370cfa976164a962f56332d5faa7c3b45cdb95a2a8b1d456`, pinned by
`backend/tests/test_installer.py`. The full licence texts are in
`backend/app/static/esptool-js-licenses.txt`, served beside it.

## Spleen 12x24 and 8x16 bitmap fonts (glyph data compiled into firmware images)

From 0.1.218 the images also contain the printable ASCII glyphs of Spleen 8x16
(https://github.com/fcambus/spleen, commit a4ae62c845208929ec25e609ff6cfe22925af05d,
file `spleen-8x16.bdf`, SHA-256
`f74bbf03d508791629f3b0ba37926851a7c5cd78f4fc069e7a270447d82c48dd`), converted
unchanged into `firmware/core/include/meshable/ui/font_spleen_8x16.hpp` by
`tools/ui_font_8x16.py`, under the same licence as below. Meshable's icons
(`firmware/core/include/meshable/ui/markup.hpp`) are original pixel art.

From 0.1.214 the Pager and T-Deck Plus firmware images contain the printable
ASCII glyphs of Spleen 12x24 by Frederic Cambus
(https://github.com/fcambus/spleen, commit 64aa9c9e106206d4b37d132d1dc6ee4336bf917e, file
`spleen-12x24.bdf`, SHA-256 `c7c604cd669ae881427e633d790592bc4fd07b16044464b64c54f254397684a2`), converted unchanged into
`firmware/core/include/meshable/ui/font_spleen_12x24.hpp` by
`tools/ui_font.py`. Spleen is distributed under the BSD 2-Clause License:

    Copyright (c) 2018-2026, Frederic Cambus
    All rights reserved.

    Redistribution and use in source and binary forms, with or without
    modification, are permitted provided that the following conditions are met:

      * Redistributions of source code must retain the above copyright
        notice, this list of conditions and the following disclaimer.

      * Redistributions in binary form must reproduce the above copyright
        notice, this list of conditions and the following disclaimer in the
        documentation and/or other materials provided with the distribution.

    THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
    AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
    IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
    ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS
    BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
    CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
    SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
    INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
    CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
    ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
    POSSIBILITY OF SUCH DAMAGE.

Anyone redistributing a firmware image must keep this notice.

## Inter (letter outlines compiled into firmware images)

From 0.1.259 the names on street maps are written with 499 letters of Inter
SemiBold, Version 4.000 (https://github.com/rsms/inter, file
`Inter-SemiBold.otf`, SHA-256
`bd68706b7bf8b3c580ae57685a2116bb1704b3a9998309ccfec7cd486f8a593e`).
`tools/make_letters.py` turned their curves into short straight pieces and wrote
them into `firmware/core/include/meshable/map/letters_inter.hpp`. That file is a
Modified Version in the sense of the license and stays under it:

    Copyright 2016 The Inter Project Authors (https://github.com/rsms/inter)

    This Font Software is licensed under the SIL Open Font License, Version 1.1.
    This license is also available with a FAQ at: https://openfontlicense.org

    SIL OPEN FONT LICENSE Version 1.1 - 26 February 2007

    PREAMBLE
    The goals of the Open Font License (OFL) are to stimulate worldwide
    development of collaborative font projects, to support the font
    creation efforts of academic and linguistic communities, and to
    provide a free and open framework in which fonts may be shared and
    improved in partnership with others.

    The OFL allows the licensed fonts to be used, studied, modified and
    redistributed freely as long as they are not sold by themselves. The
    fonts, including any derivative works, can be bundled, embedded,
    redistributed and/or sold with any software provided that any
    reserved names are not used by derivative works. The fonts and
    derivatives, however, cannot be released under any other type of
    license. The requirement for fonts to remain under this license
    does not apply to any document created using the fonts or their
    derivatives.

    DEFINITIONS
    Font Software refers to the set of files released by the
    Copyright Holder(s) under this license and clearly marked as such.
    This may include source files, build scripts and documentation.

    Reserved Font Name refers to any names specified as such after
    the copyright statement(s).

    Original Version refers to the collection of Font Software
    components as distributed by the Copyright Holder(s).

    Modified Version refers to any derivative made by adding to,
    deleting, or substituting in part or in whole any of the components
    of the Original Version, by changing formats or by porting the Font
    Software to a new environment.

    Author refers to any designer, engineer, programmer, technical
    writer or other person who contributed to the Font Software.

    PERMISSION & CONDITIONS
    Permission is hereby granted, free of charge, to any person
    obtaining a copy of the Font Software, to use, study, copy, merge,
    embed, modify, redistribute, and sell modified and unmodified copies
    of the Font Software, subject to the following conditions:

    1) Neither the Font Software nor any of its individual components,
       in Original or Modified Versions, may be sold by itself.

    2) Original or Modified Versions of the Font Software may be bundled,
       redistributed and/or sold with any software, provided that each
       copy contains the above copyright notice and this license. These
       can be included either as stand-alone text files, human-readable
       headers or in the appropriate machine-readable metadata fields
       within text or binary files as long as those fields can be easily
       viewed by the user.

    3) No Modified Version of the Font Software may use the Reserved Font
       Name(s) unless explicit written permission is granted by the
       corresponding Copyright Holder. This restriction only applies to
       the primary font name as presented to the users.

    4) The name(s) of the Copyright Holder(s) or the Author(s) of the
       Font Software shall not be used to promote, endorse or advertise
       any Modified Version, except to acknowledge the contribution(s)
       of the Copyright Holder(s) and the Author(s) or with their
       explicit written permission.

    5) The Font Software, modified or unmodified, in part or in whole,
       must be distributed entirely under this license, and must not be
       distributed under any other license. The requirement for fonts to
       remain under this license does not apply to any document created
       using the Font Software.

    TERMINATION
    This license becomes null and void if any of the above conditions
    are not met.

    DISCLAIMER
    THE FONT SOFTWARE IS PROVIDED AS IS, WITHOUT WARRANTY OF ANY KIND,
    EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO ANY WARRANTIES OF
    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT
    OF COPYRIGHT, PATENT, TRADEMARK, OR OTHER RIGHT. IN NO EVENT SHALL
    THE COPYRIGHT HOLDER BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, INCLUDING ANY GENERAL, SPECIAL, INDIRECT, INCIDENTAL, OR
    CONSEQUENTIAL DAMAGES, WHETHER IN AN ACTION OF CONTRACT, TORT OR
    OTHERWISE, ARISING FROM, OUT OF THE USE OR INABILITY TO USE THE FONT
    SOFTWARE OR FROM OTHER DEALINGS IN THE FONT SOFTWARE.

Anyone redistributing a firmware image must keep this notice.

## Facts used by Bluetooth contacts (no code imported)

- T-Deck trackball pins (GPIO 3 up, 15 down, 1 left, 2 right, falling edge):
  LilyGoLib `arduino/temporary_tdeck/variants/lilygo_tdeck/pins_arduino.h` at
  7d81fa3690783fb5f97ae11e1c11b052af63c486, matching Meshtastic
  `variants/esp32s3/t-deck/variant.h` at efdecd36e44ffb6c8ad61a45eb322ebd789a6c4f
  (`TB_UP`/`TB_DOWN`/`TB_LEFT`/`TB_RIGHT`, threshold 3).
- Meshtastic region and modem-preset codes, region frequency ranges, licensed
  bands and per-region preset lists: transcribed as facts from Meshtastic
  firmware efdecd36e44ffb6c8ad61a45eb322ebd789a6c4f
  (`src/mesh/generated/meshtastic/config.pb.h`, `src/mesh/RadioInterface.cpp`).
- MeshCore USA/Canada (Recommended) preset (910.525 MHz, BW 62.5 kHz, SF7, CR5)
  and the rule that frequency, bandwidth and spreading factor must match: the
  official MeshCore FAQ (`docs/faq.md`, meshcore-dev/MeshCore main at
  0ec908371c9e3e6c9244edff323990cfcf794a88) and community configuration guides.

## Facts used by MeshCore messaging (no code imported, v0.1.232)

- MeshCore wire format and behaviour, transcribed as facts from
  meshcore-dev/MeshCore at 0ec908371c9e3e6c9244edff323990cfcf794a88 (MIT,
  Scott Powell / rippleradios.com): packet header, path and transport
  fields (`src/Packet.cpp`), payload types, encrypt-then-MAC (AES-128-ECB,
  2-byte HMAC-SHA256) and the packet hash (`src/Utils.cpp`, `src/Mesh.cpp`),
  adverts, direct text, acknowledgements, path returns and the Public
  channel key (`src/helpers/BaseChatMesh.cpp`, `src/helpers/AdvertDataHelpers.cpp`,
  `examples/companion_radio/MyMesh.cpp`), sync word 0x12 and the preamble
  rule (`src/helpers/radiolib/RadioLibWrappers.h`).
- Ed25519 identities: written for Meshable on the TweetNaCl approach (public
  domain) and RFC 8032; MeshCore's bundled orlp ed25519 (zlib licence) was
  compiled separately only as a test oracle. Its outputs (keys, expanded
  keys, signatures, shared secrets) appear as test vectors in
  `firmware/tests/test_meshcore.cpp`; none of its code is in this project.

## Facts used by Meshtastic LoRa and NFC join tags (no code imported, v0.1.215)

- Meshtastic over-the-air facts: region duty cycles, power limits, profile
  spacing and padding, override slots, modem presets, slot hashing (djb2),
  frequency formula, default channel key, channel hash, packet header layout
  and AES-CTR nonce, transcribed as facts from meshtastic/firmware
  555ebe419135d4f9daab63f62f9188fe95f736a8 (`src/mesh/RadioInterface.{h,cpp}`,
  `MeshRadio.h`, `Channels.{h,cpp}`, `CryptoEngine.cpp`,
  `DisplayFormatters.cpp`). Protobuf field numbers from meshtastic/protobufs
  65c3d2893dae5685ac835695d998d217d541bf6d (`mesh.proto`, `portnums.proto`, `channel.proto`,
  `apponly.proto`, `config.proto`). Meshable's encoders are its own.
- LR1121 command opcodes, parameter layouts, IRQ bits, TCXO delay units and
  PA selection: Semtech's documented command set as used by RadioLib
  (jgromes/RadioLib 4790154a305195bd5bda4429835d0b0b12a14ca8, MIT). Pager LR1121 TCXO voltage and DIO5/DIO6 RF
  switch table: Meshtastic `variants/esp32s3/tlora-pager` and LilyGoLib
  `src/LilyGo_LoRa_Pager.cpp` (7d81fa3690783fb5f97ae11e1c11b052af63c486).
- ST25R3916 register addresses, direct command codes, interrupt bits and the
  NFC-A 106 kbit/s receiver settings: values from the ST25R3916 datasheet as
  listed in ST's RFAL port (stm32duino/ST25R3916 f2617beece4cf513a50ee4f22972cee9e642bb6f). No ST code is
  included; NTAG21x and NFC Forum Type 2 / NDEF facts are from the public
  NXP and NFC Forum specifications.
- AES (FIPS-197) is implemented from the standard; test vectors are from
  FIPS-197 Appendix C and NIST SP 800-38A F.5.1.

## Cryptography for Meshtastic private messages (v0.1.222, no code imported)

`firmware/core/include/meshable/mesh/x25519.hpp` is written for Meshable
after the design of TweetNaCl's `crypto_scalarmult` (Daniel J. Bernstein,
Bernard van Gastel, Wesley Janssen, Tanja Lange, Peter Schwabe and Sjaak
Smetsers; https://tweetnacl.cr.yp.to/, public domain): 16 limbs of 16 bits and
a constant-time Montgomery ladder, with the carry rewritten to avoid shifting
negative values. `sha256.hpp` follows FIPS 180-4 and `ccm.hpp` RFC 3610 /
NIST SP 800-38C. They are checked against the published test vectors (FIPS
180-4 examples, RFC 7748 sections 5.2 and 6.1, RFC 3610 packet vector 1) and,
outside the repository, against Python `cryptography` 50.0.1.

The Meshtastic PKI frame layout (X25519, SHA-256 of the shared secret,
AES-256-CCM with an 8-byte tag and the extra-nonce trailer) is taken as facts
from the meshtastic/firmware developer notes (`.github/copilot-instructions.md`,
develop branch) and the meshtastic-sdk protocol reference (section 10); field
numbers and routing error codes from meshtastic/protobufs. No Meshtastic code
is copied.
