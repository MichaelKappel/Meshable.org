# Meshable OS

![Meshable network concept artwork](Meshable-Web/app/static/meshable-hero.webp)

The site uses transparent, optimized PNG brand assets; the embedded mark is a 97-byte indexed asset rather than a full image.

**Stay connected beyond the internet.** An offline-first communications operating system in development for mesh-capable devices, starting with the LILYGO T-LoRa Pager LR1121 (ESP32-S3). Our goal is native MeshCore and Meshtastic support on multiple platforms, with a messaging-first interface, accessible controls and SD-first storage.

[Website](https://meshable.org) · [User manual](https://meshable.org/docs) · [Interface tour](https://meshable.org/tour) · [Guided practice](https://meshable.org/learn) · [Project status](https://meshable.org/status) · [Volunteer](https://github.com/MichaelKappel/Meshable.org/issues/1)

**Project version: @PROJECT_VERSION@ · Pre-alpha · Public community development**

> No approved firmware is available. The installer is locked. Host simulator tests and detached SDK-double tests are not genuine ESP32-S3 compilation, physical radio interoperability or permission to flash. Do not boot or flash the diagnostic on a device.

## What you can do today

| Area | Current capability | Boundary |
| --- | --- | --- |
| Messaging | Compose, review, pause and resume drafts; inspect outbox, return still-queued messages to drafts, and browse unread inbox and review cleanup of read matches | Synthetic adapters, no physical RF or delivery proof |
| Networks | Explicit Meshtastic and MeshCore selection | Native engines remain goals; no simultaneous single-radio receive or bridge |
| Power and controls | Logical screen-off message handling, countdown, alerts and reversible Energy Saver | Physical battery life, audio, keys and display unverified |
| Storage | Explicit saves, contacts, bounded history and streaming archive page search, terminal media-loss retirement, backup workflows in disposable host storage | No validated physical SD durability or production credential vault |
| Website | User manual, interface tour, compatibility, support, contributor hub and locked installer | Hosting version must be verified separately |

## Quick start — Linux host simulator

Install CMake 3.20+, a C++17 compiler, OpenSSL 3 development headers, Python 3.10+ and Node.js using your development environment's trusted package manager. Clone the public repository, or extract the matching source package. Confirm the source version before following a version-specific manual.

```sh
git clone https://github.com/MichaelKappel/Meshable.org.git
cd Meshable.org
grep '^project(Meshable VERSION ' CMakeLists.txt
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/meshable_pager_simulator
```

From an extracted package root, use `cd Meshable` instead of the clone steps. If the CMake version differs from the project version at the top of this README, or the website reports a different version, stop and obtain a matching checkout; do not assume an older public branch or a new ZIP filename means the site has been updated. Enter `help` in the simulator; use synthetic peers and messages, not private data. See the [getting started guide](https://meshable.org/docs/getting-started) and [recorded workflows](https://meshable.org/tour), or save the [offline field guide](https://meshable.org/docs/offline) before leaving internet coverage. On a selected source-review checkout, `python tools/check_public_source.py` runs the host, portal and manual checks without private engineering records.

## Website development

From the repository root:

```sh
cd Meshable/backend
python -m unittest discover -s tests -v
python run.py
```

Open http://127.0.0.1:8000/ (local development only). The canonical site lives in `Meshable/backend/`; the deployable `Meshable-Web/` tree is exported from it. Do not edit those two trees independently. The website and firmware share one version. For deployment, the operator extracts the website-only ZIP into the configured private WSGI application directory, restarts it and verifies its actual served identity; see [deployment instructions](Meshable-Web/DEPLOY.md) and [live deployment identity](https://meshable.org/deployment).

## Repository map

| Path | Purpose |
| --- | --- |
| `Meshable/firmware/` | Portable core, board support and detached native diagnostic candidates |
| `Meshable/simulator/` | Host-only development and synthetic workflows |
| `Meshable/backend/` | Canonical Python WSGI website and tests |
| `Meshable/tools/` | Build and verification tools |
| `Meshable-Web/` | Matching deployable website |
| `.github/workflows/` | Switched-off notices; nothing runs on GitHub |

## Help us build Meshable

Developers and testers are welcome, especially ESP-IDF/C++, LR1121 and native mesh engineers, Pager owners, security reviewers, accessibility and documentation contributors. Start with [CONTRIBUTING.md](CONTRIBUTING.md), [the contributor hub](https://meshable.org/contribute) or [the recruitment issue](https://github.com/MichaelKappel/Meshable.org/issues/1).

Use the [native build readiness workshop](https://meshable.org/build-readiness) and read-only `python tools/review_public_overlay.py /absolute/checkout /absolute/review.zip --sha256 EXPECTED_SHA256` from the extracted Meshable directory to review both repository trees together. The report does not authorize publication or delete existing tracked paths.

Our critical path is a genuine pinned ESP-IDF build, reproducibility and memory evidence, reviewed recovery and safe board bring-up, then native interoperability and release qualification. No hosted run or hardware operation is implied by a contribution.

## License, safety and security

The owner selected GNU GPLv3 (GPL-3.0-only) as the intended license for original project-owned software. See [license text](LICENSE) and [licensing scope](Meshable/LICENSING.md). Third-party materials have separate terms; public visibility is not blanket redistribution clearance. See [security reporting](SECURITY.md), [third-party notices](Meshable/THIRD_PARTY_NOTICES.md) and [code of conduct](Meshable/CODE_OF_CONDUCT.md).

Meshable is experimental and not a substitute for emergency communications. See the [disclaimer](https://meshable.org/disclaimer), [draft terms](https://meshable.org/terms) and [draft privacy notice](https://meshable.org/privacy). Website deployment, hardware testing and firmware releases require separate validation.

For a browser-local deployment identity comparison, see https://meshable.org/tools/deployment-check. Confirm exact served content with the unchanged extracted website package’s `verify_deployment.py`.
