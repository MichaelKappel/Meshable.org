# Meshable v0.1.260 — checking a ZIP in to GitHub

The ZIP is the complete project root, with `.uai/`, `.github/`, `backend/`, `docs/`, `firmware/`, `simulator/` and `tools/` side by side and no folder around them. The repository is https://github.com/MichaelKappel/Meshable.org. Only the owner checks in; nothing here gives an agent that right.

## Replace the working tree safely

1. Compare the ZIP's SHA-256 with the one given with it.
2. Extract it over the clean working copy and overwrite everything. Keep the `.git` folder. Files that a newer version no longer has stay behind; the check in step 4 names them.
3. Look at the changes. **Every check-in must include `CMakeLists.txt`, `firmware/core/include/meshable/version.hpp`, `backend/app/interfaces/http.py` and the files in `.uai/` whenever the version changed.** If they are missing, Git has not looked at them: see below.
4. If Python is at hand: stage everything, then run `python tools/package.py --check-public-root` and `python tools/verify_handoff.py`. The first compares what is staged with the files on disk; the second refuses a mixed version.
5. Commit with the title and description from the handoff, and push. Nothing runs on GitHub: the files in `.github/workflows` are switched off and may be deleted ([rule](.uai/taboo.uai)). To see that everything arrived: `python tools/check_public_copy.py --zip THE_ZIP`.

### When Git misses changed files

Git looks at a file's date and size first and opens it only when one of them changed. In ZIPs made before 2026-12-24 every file had the same date, so a change that kept the size, such as the next version number, was not noticed. The repository collected older copies that way: at v244, eleven of them. ZIPs made since then give a file a new date whenever its content changed, and the next check-in brings the missing files along by itself. If a check-in still looks too small, `git add --renormalize .` makes Git read every file again.

## Review boundaries

Project research is public by owner direction. Redistribution rights of third-party material are a separate review, embedded figures and quotations included. The withheld creative-method PDF is absent on purpose, and the check enforces it. Do not commit credentials, private account settings, device data, SDK output or raw logs; the automatic screening is not a complete secret audit or a rights clearance. See [LICENSING.md](LICENSING.md), [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [current progress](.uai/progress.uai#current-root-milestone). Host-specific `.htaccess` lines belong on the deployed site only, never in Git.

## Website

A check-in does not deploy anything. The same ZIP goes over the hosting root as described in [DEPLOY.md](backend/DEPLOY.md); keep the existing Python application, the host-managed `.htaccess` lines and `meshable-private/`. If the site answers 403 after a clean replacement: [recovery](backend/DEPLOY.md#http-403-after-a-clean-deployment).
