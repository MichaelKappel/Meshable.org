# Meshable website — local or Spaceship hosting

The complete project ZIP contains this canonical Python WSGI website (no third-party Python dependencies), firmware source and reviewed public project materials. It is not a firmware image.

## Run on your own computer

1. Extract the complete project ZIP to a folder; open its `backend/` directory. Install Python 3.10 or later if necessary.
2. Open a terminal in that folder and run `python run.py` (on Windows, `py -3 run.py` also works if Python Launcher is installed).
3. Open http://127.0.0.1:8000/ in desktop Chrome or Edge. Keep the terminal open. Ctrl+C stops the local server. Localhost is appropriate for development; public hosting must use HTTPS. The supported entry scripts load one source-only Python generation. For updates, fully restart the application rather than reloading individual modules.

## Install existing firmware using its original project

The Installer page links to the official LILYGO Flash Lab, MeshCore and Meshtastic flashers. They are separate sites requiring internet, USB permission, a compatible browser and the correct hardware variant. Verify the LR1121 marking and exact PCB, back up needed data and know the vendor recovery process before choosing an image. No third-party binaries are bundled or relabeled as Meshable.

## Meshable firmware status

No compiled, approved Meshable firmware or browser serial transport is included. The installer is locked. It does not ask for USB permission. The advanced local file check accepts a private `flash-plan.json` plus the three binary parts generated from a genuine native compile by the separately supplied private source tools. It checks sizes, ranges, headers and SHA-256 locally; it is not release authentication or a flash button. Never use compile-only probe artifacts as a production OS.

## Spaceship / cPanel

Read DEPLOY.md. Deploy the complete project ZIP to the configured project directory. Keep the cPanel application root `meshable.org/backend` and the document root `meshable.org`. Merge the marked portable root `.htaccess` guard with existing hosting directives. If the homepage returns 403 after a wipe, restore the cPanel registration and restart; the portable guard cannot recreate unknown host-specific paths. Never put private material in a served document root. See DEPLOY.md for route and access verification. Keep the previous deployment for rollback. No hosting changes were performed on your behalf.

## Private firmware admin

On the verified hosted site, open `/admin/setup`. No review marker is needed for owner access. Open `meshable-diagnostics/owner-access.private` using File Manager; visit the single-use HTTPS link yourself. It creates a short owner session and redirects to `/admin`. No password or verifier is needed for this dashboard or hosting compatibility test. Sign out when finished. Only the separate `admin-access.private` diagnostic link is intended for sharing. Candidate uploads require the fixed root-local `meshable-private/` directory and fresh HTTP protection proof. Run the owner compatibility test to initialize it. No outside-root directory is supported. Existing legacy verifier authentication is supported only at the fixed location. No release or device writes are enabled.

## Inspect and optionally sign a candidate

Use Inspect next to a stored candidate to view the verified plan, exact ZIP hash and review status. The server rechecks ZIP contents before each download. For an independently signed compile-only review, follow DEPLOY.md's Optional signed candidate review section. It requires a trusted OpenSSL CLI on the offline review computer and host, plus a separately configured public key. The existing admin login is unchanged. This is not a release-promotion or flashing interface.

## One-file candidate upload

On your authorized SDK computer, use the **private source** (not this website ZIP): create a new empty private directory (mode 700 on POSIX), then run `python tools/prepare_native_candidate.py /absolute/private/candidate-work` from its source root. To reuse a matching existing build receipt, add `--evidence /absolute/private/native-evidence`. The tool builds (unless reusing evidence), verifies the receipt and stages one `meshable-candidate.zip`. Upload it under **Upload a prepared candidate ZIP** in `/admin`; compare the displayed SHA-256 with the build-host result. The ZIP is not a firmware image and cannot flash a device. The old four-file form still works. No private keys, logs or receipts are included in the ZIP.

## Website documentation maintenance
The owner deploys this tree from the public repository. The canonical files are exported from Meshable/backend. Check /docs, /status, /contribute, /disclaimer, /terms and /privacy after deployment; review draft legal pages and actual hosting privacy practices before adoption.

## Verify the deployed version, not just the filename

Run `python verify_deployment.py` from the extracted website folder. The version and full build fingerprint must match `DEPLOYMENT-ID.txt`. After deploying and restarting Passenger, open https://meshable.org/deployment and run `python verify_deployment.py --url https://meshable.org` from the unchanged local extracted folder or the canonical deployed root using its existing Python environment. Live checking permits host-managed directives outside the exact portable guards; archive verification without `--url` remains strict. If the check fails, do not treat the site as updated. Check the correct app path, restart and cache configuration; see DEPLOY.md. Never regenerate the manifest on the live host to silence a mismatch.

## Share one read-only diagnostic report

After deployment, visit `/deployment` over canonical HTTPS. The page shows whether a harmless public control and two `.private` fixtures passed live HTTP mapping/denial checks. On a compatible host the app automatically creates `meshable-diagnostics/admin-access.private` **inside the deployed site directory**, beside `passenger_wsgi.py`. No terminal, external directory or new environment variables. Preserve the active `.htaccess` denial rule. Open the current full HTTPS fragment URL; no manual marker is required. JavaScript exchanges it with a bounded POST and displays JSON. Review hosting protection and request-body logging as described in DEPLOY.md. Reload `/deployment` to refresh an expired URL and reopen the access file; successful redemption rechecks protection and rotates it. If setup is blocked, use the visible reason rather than weakening security. Existing external diagnostics settings are disabled, not migrated. Delegated access includes bounded active hosting checks, but cannot grant owner authority. Native/release gates are unchanged.

For an intentionally extracted backend-only local preview, use `python run.py --isolated-preview`. This is not a production layout and cannot issue or redeem delegated diagnostics. Normal deployment always requires the complete project. On a failed acceptance observation restore the verified source tree and restart all workers; do not regenerate the live manifest.

For owner access, use the separate private owner URL described above; no browser password generator or mandatory verifier.

## Hosting panel build prerequisites

In the existing Python application (root `meshable.org/backend`), select **Run Pip Install → requirements.txt**. The supplied manifest installs CMake 3.x and Ninja 1.x as build prerequisites. Do not edit the deployed manifest; it is part of deployment identity. Restart and return a new delegated diagnostics report. PATH and Python scripts-directory discovery are separate observations, not executable verification. The SDK and compiler still require the pinned vendor installation in a reviewed private workspace. The panel’s Execute python script control is a potential owner-operated route; no SDK or build execution through it is authorized or verified yet.

Owner storage rule: run the owner hosting compatibility test to initialize the fixed project-root `meshable-private/` directory. Never use an outside-root location or publish its bytes. Candidate operations require fresh HTTP protection checks.
