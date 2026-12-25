#!/usr/bin/env python3
"""Build FreeInk for every board with PlatformIO, optionally comparing against a git ref.

Two projects can be built:

  sdk         The SDK's own platformio.sample.ini (the reference configuration for
              an external project), every [env:*] in it, with a generated main.cpp
              that includes every FreeInk library in the env.
  crosspoint  A copy of a CrossPoint checkout, one env per board (release and
              slim variants skipped). The checkout itself is not modified.

The SDK under test is copied into the project, so the build sees exactly the
files in this checkout, including uncommitted and untracked ones (.gitignore is
respected). With --ref, the same envs are first built against that git ref of
the SDK, at the same path, and each env's firmware is compared section by
section. A refactor that should not change behaviour should produce identical
sections.

Examples:
  tools/build-test/build_boards.py sdk --ref HEAD
  tools/build-test/build_boards.py crosspoint --project ../crosspoint-reader --ref HEAD
  tools/build-test/build_boards.py sdk --envs xteink sticky
  tools/build-test/build_boards.py crosspoint --project ../crosspoint-new \\
      --ref main --ref-project ../crosspoint-old

In sdk mode the ref is built from its own platformio.sample.ini, so a library may
move between the two. In crosspoint mode --ref-project does the same job.

Exit status is non-zero if an env fails to build with the working tree. With
--ref it is non-zero if an env builds at the ref but not with the working tree,
builds only with the working tree (nothing to compare), or gives different
firmware. An env that fails in both does not count.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

SDK_ROOT = Path(__file__).resolve().parents[2]
# Pin __DATE__/__TIME__ so two builds of the same code produce identical firmware.
BUILD_ENV = dict(os.environ, PLATFORMIO_BUILD_FLAGS=" ".join([
    os.environ.get("PLATFORMIO_BUILD_FLAGS", ""), "-Wno-builtin-macro-redefined",
    "'-D__DATE__=\"Jan 01 2000\"'", "'-D__TIME__=\"00:00:00\"'"]).strip())
WORKTREE = "worktree"


# --- SDK snapshots ------------------------------------------------------------------------------

def populate_sdk(dest: Path, ref):
    """Fill dest with the SDK at `ref`, or with the working tree when ref is None."""
    if dest.exists():
        shutil.rmtree(dest)
    dest.mkdir(parents=True)
    if ref is not None:
        archive = subprocess.run(["git", "-C", str(SDK_ROOT), "archive", ref], check=True, capture_output=True).stdout
        subprocess.run(["tar", "-x", "-C", str(dest)], input=archive, check=True)
    else:
        copy_tracked(SDK_ROOT, dest, others=True)
    # Submodules (libs/display/epdiy): git archive and ls-files leave them out. Copy each
    # initialized one at the commit `ref` pins, or as checked out for the working tree.
    tree = subprocess.run(["git", "-C", str(SDK_ROOT), "ls-tree", "-r", "-z", ref or "HEAD"],
                          check=True, capture_output=True).stdout.decode().split("\0")
    for entry in filter(None, tree):
        meta, rel = entry.split("\t", 1)
        mode, _type, sha = meta.split()
        if mode != "160000" or not (SDK_ROOT / rel / ".git").exists():
            continue
        if ref is None:
            copy_tracked(SDK_ROOT / rel, dest / rel)
        else:
            archive = subprocess.run(["git", "-C", str(SDK_ROOT / rel), "archive", sha],
                                     check=True, capture_output=True).stdout
            subprocess.run(["tar", "-x", "-C", str(dest / rel)], input=archive, check=True)


def copy_tracked(repo: Path, dest: Path, others=False):
    """Copy a checkout's tracked files (and untracked, unignored ones with others) to dest."""
    args = ["ls-files", "-z", "--cached"] + (["--others", "--exclude-standard"] if others else [])
    files = subprocess.run(["git", "-C", str(repo), *args], check=True, capture_output=True).stdout.decode().split("\0")
    for rel in filter(None, files):
        src = repo / rel
        if src.is_file():  # skips files deleted in the working tree, and submodule entries
            (dest / rel).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, dest / rel)


# --- Projects -------------------------------------------------------------------------------------

def ini_envs(ini_text):
    """[(env name, body)] for every uncommented [env:*] section."""
    return [(m.group(1), m.group(2)) for m in
            re.finditer(r"^\[env:([^\]]+)\]\n(.*?)(?=^\[|\Z)", ini_text, re.S | re.M)]


def setup_sdk_project(project: Path, sdk: Path, platform=None):
    """Generate a project from the platformio.sample.ini of `sdk`. Returns its env names."""
    (project / "src").mkdir(parents=True, exist_ok=True)
    ini = (sdk / "platformio.sample.ini").read_text()
    active = "\n".join(l for l in ini.splitlines() if not l.lstrip().startswith(";"))
    used = set(re.findall(r"symlink://freeink-sdk/(libs/[\w/]+)", active))

    # Also compile the hardware libraries the sample leaves commented out, when they
    # need nothing outside the SDK.
    extra = []
    for lib in sorted((sdk / "libs/hardware").iterdir()):
        rel = f"libs/hardware/{lib.name}"
        if rel in used or not (lib / "library.json").exists():
            continue
        if re.search(r'"dependencies"\s*:\s*\{[^}]*"[^"]+/', (lib / "library.json").read_text()):
            continue  # registry dependency
        if lib.name.startswith("Board"):
            continue  # board-support libs need their env's injected config
        extra.append(f"  {lib.name}=symlink://freeink-sdk/{rel}")
        used.add(rel)
    anchor = "lib_deps =\n  BoardConfig=symlink://freeink-sdk/libs/hardware/BoardConfig\n"
    if anchor not in ini:
        sys.exit("platformio.sample.ini: [base] lib_deps no longer starts with BoardConfig; update build_boards.py")
    ini = ini.replace(anchor, anchor + "".join(l + "\n" for l in extra), 1)
    if platform:
        ini, n = re.subn(r"^platform = .*$", f"platform = {platform}", ini, count=1, flags=re.M)
        assert n == 1
    (project / "platformio.ini").write_text(
        "; Generated by tools/build-test/build_boards.py from platformio.sample.ini.\n" + ini)

    # One main header per library; __has_include keeps env-specific libraries optional.
    # Named and ordered by library name, not path, so a moved library gives the same main.cpp.
    headers = []
    libs = {}
    for rel in used:
        manifest = sdk / rel / "library.json"
        libs[json.loads(manifest.read_text())["name"] if manifest.exists() else Path(rel).name] = rel
    for name, rel in sorted(libs.items()):
        inc = sdk / rel / "include"
        for cand in (f"{name}.h", "EInkDisplay.h" if name == "FreeInkDisplay" else None):
            if cand and (inc / cand).exists():
                headers.append(cand)
                break
    main = ["// Generated by tools/build-test/build_boards.py: compiles every FreeInk library in the env."]
    for h in headers:
        main += [f"#if __has_include(<{h}>)", f"#include <{h}>", "#endif"]
    main += ["", "void setup() { BoardConfig::holdPowerRails(); }", "void loop() {}", ""]
    (project / "src/main.cpp").write_text("\n".join(main))

    # InputManager and FrontlightManager log through the firmware's Logging.h
    # (LOG_ERR / LOG_INF / LOG_DBG(origin, format, ...)); provide a minimal one as a
    # private library, as CrossPoint does (project include/ is not on libraries' path).
    (project / "lib/Logging").mkdir(parents=True, exist_ok=True)
    (project / "lib/Logging/Logging.h").write_text("\n".join([
        "#pragma once",
        "// Generated by tools/build-test/build_boards.py: the logging macros FreeInk",
        "// libraries expect the firmware to provide.",
        "#include <Arduino.h>",
        '#define FREEINK_TEST_LOG(level, origin, format, ...) Serial.printf("[" level "] [%s] " format "\\n", origin, ##__VA_ARGS__)',
        '#define LOG_ERR(origin, format, ...) FREEINK_TEST_LOG("ERR", origin, format, ##__VA_ARGS__)',
        '#define LOG_INF(origin, format, ...) FREEINK_TEST_LOG("INF", origin, format, ##__VA_ARGS__)',
        '#define LOG_DBG(origin, format, ...) FREEINK_TEST_LOG("DBG", origin, format, ##__VA_ARGS__)',
        ""]))
    return [name for name, _ in ini_envs(ini)]


def setup_crosspoint_project(work: Path, checkout: Path):
    """Copy a CrossPoint checkout. Returns (project dir, one env per board)."""
    if not (checkout / "platformio.ini").exists():
        sys.exit(f"{checkout}: no platformio.ini (pass --project <crosspoint checkout>)")
    project = work / "crosspoint-project"
    project.mkdir(parents=True, exist_ok=True)
    for entry in checkout.iterdir():
        if entry.name in (".git", ".pio", "freeink-sdk"):
            continue
        dest = project / entry.name
        # Start each entry fresh (keeps .pio, the build cache, across runs).
        if dest.is_dir() and not dest.is_symlink():
            shutil.rmtree(dest)
        elif dest.exists() or dest.is_symlink():
            dest.unlink()
        if entry.is_dir() and not entry.is_symlink():
            shutil.copytree(entry, dest, symlinks=True, dirs_exist_ok=True)
        else:
            shutil.copy2(entry, dest)
    envs, seen = [], set()
    for name, body in ini_envs((checkout / "platformio.ini").read_text()):
        if re.search(r"gh_release|slim", name):
            continue
        devices = tuple(sorted(re.findall(r"-DFREEINK_DEVICE_(\w+)=1", body)))
        if devices and devices not in seen:
            seen.add(devices)
            envs.append(name)
    return project, envs


# --- Building -------------------------------------------------------------------------------------

def find_pio(arg):
    for cand in (arg, shutil.which("pio"), str(Path.home() / ".platformio/penv/bin/pio")):
        if cand and Path(cand).exists():
            return cand
    sys.exit("PlatformIO not found: install it (or the pioarduino IDE extension) or pass --pio")


def build(pio, project: Path, env, out: Path):
    """Build one env; copy its firmware to `out`. Returns (ok, seconds)."""
    out.mkdir(parents=True, exist_ok=True)
    # Symlinked libraries are recorded in .pio-link files whose format depends on the
    # PlatformIO core version, and a platform install can switch that core. Drop the
    # records so this build writes them fresh; the libraries themselves are not copied.
    for link in (project / ".pio/libdeps" / env).glob("*.pio-link"):
        link.unlink()
    start = time.time()
    with open(out / "build.log", "w") as log:
        ok = subprocess.run([pio, "run", "-d", str(project), "-e", env], env=BUILD_ENV,
                            stdout=log, stderr=subprocess.STDOUT).returncode == 0
    build_dir = project / ".pio/build" / env
    for name in ("firmware.elf", "firmware.bin"):
        if ok and (build_dir / name).exists():
            shutil.copy2(build_dir / name, out / name)
    return ok, time.time() - start


# --- Comparing firmware ---------------------------------------------------------------------------

def elf_sections(path: Path):
    """{name: (size, sha256)} for the allocated sections of a 32-bit little-endian ELF."""
    data = path.read_bytes()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise ValueError(f"{path}: not a 32-bit little-endian ELF")
    shoff, = struct.unpack_from("<I", data, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", data, 0x2E)
    headers = [struct.unpack_from("<IIIIII", data, shoff + i * shentsize) for i in range(shnum)]
    strtab_off = headers[shstrndx][4]
    out = {}
    for name_off, sh_type, flags, _addr, offset, size in headers:
        if not flags & 0x2:  # SHF_ALLOC: ends up in the firmware image
            continue
        name = data[strtab_off + name_off:data.index(b"\0", strtab_off + name_off)].decode()
        body = b"" if sh_type == 8 else data[offset:offset + size]  # SHT_NOBITS (.bss) has no bytes
        out[name] = (size, hashlib.sha256(body).hexdigest())
    return out


def compare(ref_dir: Path, new_dir: Path):
    """Returns (identical, description)."""
    a, b = ref_dir / "firmware.elf", new_dir / "firmware.elf"
    if not a.exists() or not b.exists():
        return False, "no firmware to compare"
    sa, sb = elf_sections(a), elf_sections(b)
    diffs = []
    for name in sorted(set(sa) | set(sb)):
        if sa.get(name) != sb.get(name):
            size_a = sa.get(name, (0, ""))[0]
            size_b = sb.get(name, (0, ""))[0]
            diffs.append(f"{name} {size_b - size_a:+d} B" if size_a != size_b else f"{name} (same size, different bytes)")
    if not diffs:
        return True, "identical"
    return False, "differs: " + ", ".join(diffs)


# --- Main -----------------------------------------------------------------------------------------

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=["sdk", "crosspoint"])
    ap.add_argument("--project", type=Path, default=SDK_ROOT.parent / "crosspoint-reader",
                    help="CrossPoint checkout (crosspoint mode; default: ../crosspoint-reader)")
    ap.add_argument("--envs", nargs="+", help="envs to build (default: every board)")
    ap.add_argument("--ref", help="also build this git ref of the SDK and compare the firmware")
    ap.add_argument("--ref-project", type=Path,
                    help="crosspoint mode: CrossPoint checkout for the --ref build, when --project "
                         "names library paths the ref does not have (default: --project)")
    ap.add_argument("--work-dir", type=Path, default=Path(tempfile.gettempdir()) / "freeink-buildtest",
                    help="build directory, reused between runs for faster rebuilds")
    ap.add_argument("--pio", help="path to the pio executable")
    ap.add_argument("--platform", help="sdk mode: replace the sample's [base] platform (URL or spec)")
    args = ap.parse_args()

    pio = find_pio(args.pio)
    work = args.work_dir.resolve()
    if args.mode == "sdk":
        project = work / "sdk-project"
        envs = setup_sdk_project(project, SDK_ROOT, args.platform)
    else:
        project, envs = setup_crosspoint_project(work, args.project.resolve())
    if args.envs:
        unknown = set(args.envs) - set(envs) if args.mode == "sdk" else set()
        if unknown:
            sys.exit(f"unknown envs: {', '.join(sorted(unknown))}; available: {', '.join(envs)}")
        envs = args.envs
    results = work / "results" / args.mode
    print(f"project: {project}\nenvs:    {' '.join(envs)}\nresults: {results}\n")

    phases = ([args.ref] if args.ref else []) + [None]
    status = {}
    for ref in phases:
        label = ref or WORKTREE
        populate_sdk(project / "freeink-sdk", ref)
        # The project must name the library paths of the SDK it is built with.
        if args.mode == "sdk":
            setup_sdk_project(project, project / "freeink-sdk", args.platform)
        elif args.ref_project:
            setup_crosspoint_project(work, (args.ref_project if ref else args.project).resolve())
        for env in envs:
            print(f"[{label}] {env} ... ", end="", flush=True)
            ok, secs = build(pio, project, env, results / label.replace("/", "_") / env)
            status[(label, env)] = ok
            print(f"{'ok' if ok else 'FAILED'} ({secs:.0f}s)")

    print("\nSummary")
    failed = False
    for env in envs:
        new_ok = status[(WORKTREE, env)]
        line = f"  {env:24} {'builds' if new_ok else 'FAILS'}"
        if args.ref:
            ref_label = args.ref.replace("/", "_")
            ref_ok = status[(args.ref, env)]
            if new_ok and ref_ok:
                same, desc = compare(results / ref_label / env, results / WORKTREE / env)
                line += f"; vs {args.ref}: {desc}"
                failed |= not same
            elif new_ok:
                line += f"; NOT COMPARED, fails at {args.ref}"
                failed = True
            elif not ref_ok:
                line += f"; also fails at {args.ref}"
            else:
                line += f"; builds at {args.ref}"
            failed |= ref_ok and not new_ok
        else:
            failed |= not new_ok
        print(line)
        if not new_ok:
            print(f"    log: {results / WORKTREE / env / 'build.log'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
