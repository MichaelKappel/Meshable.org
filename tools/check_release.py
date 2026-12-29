"""Rehearse a whole release: pack it, unpack it, and check exactly those files.

    python tools/check_release.py --work DIR                      # what every computer can do
    python tools/check_release.py --work DIR --sdk IDF [--user NAME] --previous OLD.zip
    python tools/check_release.py --list

Every step runs on the unpacked ZIP, never on the working tree, so a file that
is missing from the ZIP is found here and not on the host. Each step has a log
in DIR/logs. A run that was interrupted goes on where it stopped as long as the
ZIP is the same; --only and --skip choose steps, --zip checks an existing ZIP.

With --sdk (a pinned ESP-IDF checkout with installed tools) it also builds the
firmware of both devices the way the owner's host does, tries the installer
with those images, and runs parts of the firmware in Espressif's emulator.
These steps refuse to run as root, as the host never does: name an ordinary
account with --user; DIR and the SDK have to be readable for it, and the SDK
has to belong to it.

Nothing is published, uploaded or installed, and no device is involved.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path
from zipfile import ZipFile

try:
    import pwd
except ImportError:  # Windows: everything but the steps for an ordinary account
    pwd = None

ROOT = Path(__file__).resolve().parents[1]
PAGES = ("/", "/install", "/docs", "/support", "/releases", "/tour", "/join", "/status", "/deployment")
DEVICES = (("pager", "build-v{n}"), ("deck", "build-deck-v{n}"))
# What a log has to say about itself in the summary, up to three matches each.
FACTS = (
    re.compile(r"(\d+% tests passed.*)"),
    re.compile(r"(Ran \d+ tests in .*)"),
    re.compile(r"((?:TOTAL|Total|Firmware).*?\d+(?:\.\d+)?%.*)"),
    re.compile(r"(\d+ pages at \d+ sizes: .*)"),
    re.compile(r"(\d+ installer scenarios passed\.)"),
    re.compile(r"(Emulator: .*? passed\.)"),
    re.compile(r"(Extracted website matches \S+)"),
    re.compile(r"(\d+ long runs? .*)"),
    re.compile(r"(\d+ searches: .*)"),
)


class Failed(Exception):
    """A step did not pass; the text says why."""


@dataclass
class Context:
    work: Path
    sdk: Path = None
    tools_path: Path = None
    user: str = None
    previous: list = field(default_factory=list)
    hours: int = 8
    seeds: int = 40
    first_seed: int = 1
    inputs: int = 300000
    zip: Path = None
    version: str = ""

    @property
    def tree(self):
        return self.work / "tree"

    @property
    def own(self):
        """The copy that belongs to the ordinary user."""
        return self.work / "ordinary"

    def slot(self, pattern):
        return self.own / pattern.format(n=self.version.rsplit(".", 1)[1])


def effective_user():
    return os.geteuid() if hasattr(os, "geteuid") else 1


def digest(path):
    value = hashlib.sha256()
    with open(path, "rb") as stream:
        while block := stream.read(1 << 20):
            value.update(block)
    return value.hexdigest()


def unpack(archive, target):
    """Extracts a project ZIP after checking every name. Returns the file count."""
    with ZipFile(archive) as z:
        entries = z.infolist()
        seen = set()
        for entry in entries:
            parts = entry.filename.split("/")
            kind = (entry.external_attr >> 16) & 0o170000
            if (entry.filename.startswith("/") or "\\" in entry.filename or ".." in parts
                    or ":" in parts[0] or kind not in (0, 0o100000, 0o040000)):
                raise Failed(f"unsafe entry in the ZIP: {entry.filename!r}")
            if entry.filename.casefold() in seen:
                raise Failed(f"twice in the ZIP: {entry.filename!r}")
            seen.add(entry.filename.casefold())
        z.extractall(target)
    return len(entries)


def version_of(tree):
    found = re.search(r"project\(Meshable VERSION (\d+\.\d+\.\d+) LANGUAGES CXX\)",
                      (tree / "CMakeLists.txt").read_text(encoding="utf-8"))
    if not found:
        raise Failed("no version in CMakeLists.txt")
    return found.group(1)


def command(log, *words, cwd, env=None, user=None):
    """Runs a command with its output in `log`; raises unless it ends with 0."""
    settings = dict(os.environ if user is None else {})
    if user is not None:
        account = pwd.getpwnam(user)
        settings = {"HOME": account.pw_dir, "USER": user, "LOGNAME": user, "LANG": "C.UTF-8",
                    "PATH": os.environ.get("PATH", os.defpath)}
        # A home that does not exist would stop tools that keep a cache there.
        if not Path(account.pw_dir).is_dir():
            settings["HOME"] = str(cwd)
    settings["PYTHONDONTWRITEBYTECODE"] = "1"
    settings.update(env or {})
    extra = {}
    if user is not None:
        extra = {"user": account.pw_uid, "group": account.pw_gid, "extra_groups": []}
    log.write(("$ " + " ".join(map(str, words)) + "\n").encode())
    log.flush()
    code = subprocess.run([str(w) for w in words], cwd=cwd, env=settings, stdin=subprocess.DEVNULL,
                          stdout=log, stderr=subprocess.STDOUT, umask=0o022, **extra).returncode
    if code:
        raise Failed(f"{Path(str(words[0])).name} {Path(str(words[1])).name if len(words) > 1 else ''}"
                     f" ended with {code}")


def python(log, script, *words, cwd, **settings):
    command(log, sys.executable, "-B", script, *words, cwd=cwd, **settings)


# ---- the steps ------------------------------------------------------------------------
def step_memory(c, log):
    """Version, memory, layout of the sources and the website's own manifest agree."""
    python(log, "tools/version.py", "check", cwd=c.tree)
    python(log, "tools/sync_memory.py", cwd=c.tree)
    python(log, "tools/verify_handoff.py", cwd=c.tree)
    python(log, "tools/format_cpp.py", "--check", cwd=c.tree)
    python(log, "backend/verify_deployment.py", cwd=c.tree)


def profile(name, compiler=None):
    def step(c, log):
        words = ["--profile", name] if name != "release" else []
        python(log, "tools/check_project.py", *words, cwd=c.tree,
               env={"CXX": compiler} if compiler else None)
    step.__doc__ = {"release": "Every host test, tool test and website test, compiled for release.",
                    "ubsan": "The same with checks for undefined behavior.",
                    "asan": "The same with checks for memory errors.",
                    "coverage": "The same, counting which lines ran."}[name]
    if compiler:
        step.__doc__ = f"Every test once more, compiled with {compiler}."
    return step


def step_browser(c, log):
    """Every page of the website in a real Chromium, and the installer with a simulated device."""
    python(log, "tools/check_browser.py", cwd=c.tree)
    python(log, "tools/check_pages.py", cwd=c.tree)
    python(log, "tools/check_installer.py", cwd=c.tree)
    python(log, "tools/check_map_page.py", cwd=c.tree)


def step_long(c, log):
    """Hours in a simulated mesh and random key presses, with seeds the tests do not use."""
    build = c.work / "long"
    build.mkdir(exist_ok=True)
    include = ["-Ifirmware/core/include", "-Ifirmware/tests"]
    for name in ("test_long_run", "test_app_monkey"):
        command(log, os.environ.get("CXX", "c++"), "-std=c++17", "-O2", *include,
                f"firmware/tests/{name}.cpp", "-o", build / name, cwd=c.tree)
    for seed in range(c.first_seed, c.first_seed + c.seeds):
        seeds = {"MESHABLE_LONG_RUN_HOURS": str(c.hours), "MESHABLE_LONG_RUN_SEED": str(seed),
                 "MESHABLE_MONKEY_SEED": str(seed), "MESHABLE_MONKEY_STEPS": "60000"}
        log.write(f"Seed {seed}, {c.hours} hours\n".encode())
        command(log, build / "test_long_run", cwd=c.tree, env=seeds)
        command(log, build / "test_app_monkey", cwd=c.tree, env=seeds)
    log.write(f"{c.seeds} long runs of {3 * c.hours} hours and as many of 60000 key presses passed\n"
              .encode())


def step_input(c, log):
    """A search for input that breaks something, from records to whole devices, with a new seed."""
    python(log, "tools/fuzz.py", "--runs", str(c.inputs), "--seed", str(c.first_seed),
           "--keep", c.work / "found", cwd=c.tree)


def step_ordinary(c, log):
    """The tests of the tools and the website as an ordinary user."""
    tree = ordinary_tree(c)
    for folder in ("tools", "backend"):
        words = ("-s", "tests") if folder == "backend" else ("-s", "tools", "-p", "test_*.py")
        command(log, sys.executable, "-B", "-m", "unittest", "discover", *words,
                cwd=tree if folder == "tools" else tree / "backend", user=c.user)


def ordinary_tree(c):
    """A fresh copy of the unpacked ZIP that belongs to the ordinary user."""
    tree = c.own / "tree"
    if not tree.exists():
        c.own.mkdir(exist_ok=True)
        part = c.own / "tree.part"
        shutil.rmtree(part, ignore_errors=True)
        shutil.copytree(c.tree, part, ignore=shutil.ignore_patterns("__pycache__"))
        if c.user:
            for path in (c.own, part, *part.rglob("*")):
                shutil.chown(path, c.user, pwd.getpwnam(c.user).pw_gid)
        part.rename(tree)
    return tree


def host_build(pattern):
    def step(c, log):
        tree, slot = ordinary_tree(c), c.slot(pattern)
        if slot.exists():  # of an interrupted run; the host tool wants an empty one
            shutil.rmtree(slot)
        slot.mkdir(mode=0o700)
        if c.user:
            shutil.chown(slot, c.user, pwd.getpwnam(c.user).pw_gid)
        python(log, "tools/native_build_host.py", slot, "--sdk", c.sdk, "--device-free",
               "--candidate", cwd=tree, user=c.user, env=sdk_environment(c))
        used = json.loads((slot / "source-inventory.json").read_text())
        used = used.get("files", used) if isinstance(used, dict) else used
        wrong = [name for name, value in used.items() if digest(c.tree / name) != value]
        if wrong or not used:
            raise Failed(f"built from other sources than the ZIP: {wrong[:3]}")
        log.write(f"{len(used)} source files are those of the ZIP\n".encode())
    step.__doc__ = "Two builds of the same firmware as on the host" + (
        " (T-Deck Plus)." if "deck" in pattern else " (Pager).")
    return step


def sdk_environment(c):
    return {"IDF_TOOLS_PATH": str(c.tools_path)} if c.tools_path else {}


def step_images(c, log):
    """The installer writes the firmware just built, and the site would offer it."""
    folders = []
    for name, pattern in DEVICES:
        bundle = c.slot(pattern) / "candidate" / "meshable-candidate.zip"
        folder = c.work / "images" / name
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True)
        with ZipFile(bundle) as z:
            for member in ("bootloader.bin", "partition-table.bin", "meshable_native_probe.bin"):
                (folder / member).write_bytes(z.read(member))
        folders.append(folder)
    script = (
        "import hashlib,sys\nfrom pathlib import Path\nsys.path.insert(0,'backend')\n"
        "from app.application import experimental_release as er\n"
        "for name in sys.argv[1:]:\n"
        "    slot=Path(name); z=(slot/'candidate'/'meshable-candidate.zip').read_bytes()\n"
        "    d=er.describe(slot,{'status':'complete','state':'candidate-review-pending',"
        "'candidate_sha256':hashlib.sha256(z).hexdigest()})\n"
        "    assert d,'not accepted: '+name\n    print(slot.name,d['profile'])\n")
    # The site reads only folders of its own account.
    command(log, sys.executable, "-B", "-c", script, *(c.slot(p) for _, p in DEVICES),
            cwd=ordinary_tree(c), user=c.user)
    python(log, "tools/check_installer.py", "--images", folders[0], "--deck-images", folders[1],
           cwd=c.tree)


def step_emulator(c, log):
    """Parts of the firmware in the ESP32-S3 emulator, and what starts after interrupted updates."""
    tree, build, programs = ordinary_tree(c), c.own / "emulator", c.own / "emulator-programs"
    emulator = ("tools/emulator.py", "--build", build)
    user = {"cwd": tree, "user": c.user, "env": sdk_environment(c)}
    python(log, *emulator, "--sdk", c.sdk, **user)
    python(log, *emulator, "--no-build", "--programs", programs, **user)
    kept = c.work / "interrupted-updates"
    shutil.rmtree(kept, ignore_errors=True)
    python(log, "tools/check_installer.py", "--images", programs, "--old", programs / "old.bin",
           "--keep", kept, cwd=c.tree)
    python(log, *emulator, "--no-build", "--starts", kept, **user)
    python(log, "tools/check_loader.py", "--images", programs, cwd=c.tree, env=sdk_environment(c))


def step_update(c, log):
    """This version unpacked over older ones, as on the host: files, pages, firmware sources."""
    if not c.previous:
        raise Failed("name an older ZIP with --previous")
    probe = (
        "import json,runpy,sys\nfrom io import BytesIO\nsys.path[:0]=['tools']\n"
        "from build_native_idf import inventory\n"
        "print('INVENTORY',json.dumps(inventory(),sort_keys=True))\n"
        "app=runpy.run_path('backend/passenger_wsgi.py')['application']\n"
        "for page in sys.argv[2:]:\n"
        "    said=[]\n"
        "    env={'REQUEST_METHOD':'GET','PATH_INFO':page,'QUERY_STRING':'','SERVER_NAME':'localhost',"
        "'SERVER_PORT':'80','HTTP_HOST':'localhost','wsgi.url_scheme':'http','wsgi.input':BytesIO(),"
        "'wsgi.errors':sys.stderr,'CONTENT_LENGTH':'0','REMOTE_ADDR':'127.0.0.1'}\n"
        "    body=b''.join(app(env,lambda s,h,e=None:said.append(s)))\n"
        "    assert said[0].startswith('200'),(page,said)\n"
        "    print('PAGE',page,len(body))\n"
        "    if page=='/releases': assert ('v'+sys.argv[1]).encode() in body,'releases page is old'\n")

    def look(tree):
        found = subprocess.run([sys.executable, "-B", "-c", probe, c.version, *PAGES], cwd=tree,
                               stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=log)
        log.write(re.sub(rb"INVENTORY .*", b"INVENTORY ...", found.stdout))
        if found.returncode:
            raise Failed("the website does not answer after the update")
        return found.stdout.split(b"\n", 1)[0]

    fresh = look(c.tree)
    for old in c.previous:
        site = c.work / "site"
        shutil.rmtree(site, ignore_errors=True)
        unpack(old, site)
        before = version_of(site)
        log.write(f"From {before}\n".encode())
        private = site / "meshable-private"  # what the host keeps for itself
        private.mkdir(mode=0o700)
        (private / "kept.private").write_text("the host's own\n")
        with ZipFile(c.zip) as z:
            z.extractall(site)
        python(log, "backend/verify_deployment.py", cwd=site)
        if look(site) != fresh:
            raise Failed(f"files left by {before} change what the firmware is built from")
        if (private / "kept.private").read_text() != "the host's own\n":
            raise Failed("the update touched the host's private files")
        shutil.rmtree(site)


def step_checkin(c, log):
    """A check-in over the older versions, if named: a fresh clone passes the project's own checks."""
    repository, clone = c.work / "repository", c.work / "clone"
    for old in (repository, clone):
        shutil.rmtree(old, ignore_errors=True)
    repository.mkdir()
    quiet = {"GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_SYSTEM": os.devnull,
             **{f"GIT_{who}_{what}": "rehearsal@localhost" for who in ("AUTHOR", "COMMITTER")
                for what in ("NAME", "EMAIL")}}
    command(log, "git", "init", "-q", "-b", "main", cwd=repository, env=quiet)
    for archive in (*c.previous, c.zip):
        unpack(archive, repository)
        command(log, "git", "add", "-A", cwd=repository, env=quiet)
        command(log, "git", "commit", "-q", "-m", archive.name, cwd=repository, env=quiet)
    command(log, "git", "clone", "-q", repository, clone, cwd=c.work, env=quiet)
    python(log, "tools/package.py", "--check-public-root", "--ci-summary", cwd=clone, env=quiet)
    python(log, "tools/version.py", "check", cwd=clone)
    python(log, "tools/verify_handoff.py", cwd=clone)
    for old in (repository, clone):
        shutil.rmtree(old)


# Name, step, and what it needs besides Python: "sdk" or "previous".
STEPS = (
    ("memory", step_memory, None),
    ("check-in", step_checkin, None),
    # Early: what it finds changes the program, and everything after it runs again.
    ("long-runs", step_long, None),
    ("bad-input", step_input, None),
    ("release", profile("release"), None),
    # The other compiler objects to other things; better known before the long steps.
    ("clang", profile("release", "clang++"), None),
    ("browser", step_browser, None),
    ("update", step_update, "previous"),
    ("host-pager", host_build("build-v{n}"), "sdk"),
    ("host-deck", host_build("build-deck-v{n}"), "sdk"),
    ("images", step_images, "sdk"),
    ("emulator", step_emulator, "sdk"),
    ("ordinary-user", step_ordinary, "user"),
    ("undefined", profile("ubsan"), None),
    ("memory-errors", profile("asan"), None),
    ("coverage", profile("coverage"), None),
)


# ---- running them ---------------------------------------------------------------------
def missing(need, c):
    """Why a step cannot run here, or nothing."""
    if need == "previous" and not c.previous:
        return "no --previous ZIP"
    if need == "sdk" and not c.sdk:
        return "no --sdk"
    if need in ("sdk", "user") and effective_user() == 0 and not c.user:
        return "would run as root; name an ordinary account with --user"
    return None


def facts(log_path):
    text = log_path.read_text(encoding="utf-8", errors="replace") if log_path.exists() else ""
    return [found.strip()[:160] for pattern in FACTS for found in pattern.findall(text)[:3]]


def write_summary(c, state):
    lines = [f"# Release rehearsal of v{c.version}", "",
             f"ZIP `{c.zip.name}`, SHA-256 `{state['sha256']}`.", "",
             "| Step | Result | Time | Notes |", "| --- | --- | --- | --- |"]
    for name, step, _ in STEPS:
        done = state["steps"].get(name)
        if not done:
            lines.append(f"| {name} | not run | | {step.__doc__} |")
            continue
        notes = "; ".join(filter(None, [done.get("why", ""), *done.get("facts", [])]))
        lines.append(f"| {name} | {done['result']} | {done['seconds'] // 60} min {done['seconds'] % 60} s"
                     f" | {notes or step.__doc__} |")
    lines += ["", "No device was involved. Steps marked \"not run\" have not been checked.", ""]
    (c.work / "summary.md").write_text("\n".join(lines), encoding="utf-8")


def run_steps(c, state, chosen, steps=STEPS, out=print):
    """Runs the chosen steps that have not passed for this ZIP. Returns the failed ones."""
    logs = c.work / "logs"
    logs.mkdir(exist_ok=True)
    failed = []
    for name, step, need in steps:
        if name not in chosen:
            continue
        if state["steps"].get(name, {}).get("result") == "pass":
            out(f"      {name}: passed before")
            continue
        why = missing(need, c)
        if why:
            out(f"      {name}: not run, {why}")
            state["steps"].pop(name, None)
            continue
        out(f"      {name}: {step.__doc__}")
        started, result, why = time.monotonic(), "pass", ""
        path = logs / f"{name}.log"
        with open(path, "wb") as log:
            try:
                step(c, log)
            except (Failed, OSError, ValueError, KeyError) as problem:
                result, why = "fail", str(problem) or type(problem).__name__
                log.write(f"FAILED: {why}\n".encode())
        seconds = round(time.monotonic() - started)
        state["steps"][name] = {"result": result, "seconds": seconds, "why": why,
                                "facts": facts(path)}
        save_state(c, state)
        out(f"{result.upper()}  {name} ({seconds // 60} min {seconds % 60} s)"
            + (f": {why}; see {path}" if why else ""))
        if result == "fail":
            failed.append(name)
    return failed


def save_state(c, state):
    part = c.work / "release.json.part"
    part.write_text(json.dumps(state, indent=1), encoding="utf-8")
    part.replace(c.work / "release.json")
    write_summary(c, state)


def prepare(c, archive):
    """Packs (or takes) the ZIP and unpacks it; keeps the results of the same ZIP."""
    if archive is None:
        target = c.work / "zip"
        with open(c.work / "package.log", "wb") as log:
            python(log, "tools/package.py", "--output", target, cwd=ROOT)
        archive = target / f"Meshable-v{version_of(ROOT)}.zip"
    c.zip = archive.resolve()
    sha = digest(c.zip)
    state = {"sha256": sha, "steps": {}}
    kept = c.work / "release.json"
    if kept.exists():
        before = json.loads(kept.read_text(encoding="utf-8"))
        if before.get("sha256") == sha and c.tree.is_dir():
            state = before
    if not (c.tree.is_dir() and state.get("unpacked")):
        for old in (c.tree, c.own):
            shutil.rmtree(old, ignore_errors=True)
        state["steps"] = {}
        count = unpack(c.zip, c.tree)
        state["unpacked"] = count
    c.version = state["version"] = version_of(c.tree)
    save_state(c, state)
    return state


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    names = [name for name, *_ in STEPS]
    parser.add_argument("--work", type=Path, help="directory outside the source, kept between runs")
    parser.add_argument("--zip", type=Path, help="check this ZIP instead of packing one")
    parser.add_argument("--previous", type=Path, action="append", default=[], help="an older ZIP to update from")
    parser.add_argument("--sdk", type=Path, help="pinned ESP-IDF checkout with installed tools")
    parser.add_argument("--tools-path", type=Path, help="IDF_TOOLS_PATH of that SDK")
    parser.add_argument("--user", help="ordinary account for the steps that must not run as root")
    parser.add_argument("--hours", type=int, default=8, help="simulated hours of each long run")
    parser.add_argument("--seeds", type=int, default=40, help="how many long runs")
    parser.add_argument("--first-seed", type=int, help="where the seeds start (default: other ones for every version)")
    parser.add_argument("--only", help="steps, separated by commas")
    parser.add_argument("--skip", help="steps, separated by commas")
    parser.add_argument("--list", action="store_true", help="say what the steps are")
    args = parser.parse_args(argv)
    if args.list:
        for name, step, need in STEPS:
            print(f"{name:14} {step.__doc__}" + (f" Needs --{need}." if need in ("sdk", "previous") else ""))
        return 0
    for text in (args.only, args.skip):
        for name in filter(None, (text or "").split(",")):
            if name not in names:
                parser.error(f"Unknown step {name}; there are " + ", ".join(names))
    if not args.work:
        parser.error("--work is needed")
    work = args.work.resolve()
    if work.is_relative_to(ROOT):
        parser.error("--work has to be outside the source")
    if args.user and effective_user() != 0:
        parser.error("--user is for root; an ordinary user needs none")
    work.mkdir(parents=True, exist_ok=True)
    tools_path = args.tools_path or (Path(os.environ["IDF_TOOLS_PATH"]) if os.environ.get("IDF_TOOLS_PATH") else None)
    c = Context(work, args.sdk and args.sdk.resolve(), tools_path and tools_path.resolve(), args.user,
                [p.resolve() for p in args.previous], max(1, args.hours), max(1, args.seeds),
                args.first_seed or 1000 * int(version_of(ROOT).split(".")[-1]))
    chosen = args.only.split(",") if args.only else names
    chosen = [name for name in chosen if name not in (args.skip or "").split(",")]
    try:
        state = prepare(c, args.zip)
    except Failed as problem:
        print(f"FAIL  the ZIP: {problem}")
        return 1
    print(f"Release rehearsal of v{c.version}, ZIP {state['sha256']}, {state['unpacked']} entries")
    failed = run_steps(c, state, chosen)
    print(f"Summary: {work / 'summary.md'}")
    if failed:
        print("FAILED: " + ", ".join(failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
