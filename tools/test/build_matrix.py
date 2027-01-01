#!/usr/bin/env python3
"""Compile the SDK's public headers in every configuration a consumer can pick, without building anything.

Checks, each a `-fsyntax-only -Werror` compile against the declaration stubs in tools/test/stubs:

  alone     every public header (libs/*/*/include/** and BoardConfig's boards/*/*/include/**) as the only
            include of a file, for the X4: it includes what it uses.
  device    all public headers together, once per FREEINK_DEVICE_* flag the board headers define.
  env       the configuration-dependent public headers together, with the -D flags of each env in
            platformio.sample.ini.
  cap       the configuration-dependent public headers together for the X4 and for the X4 Pro, with each
            FREEINK_CAP_* the SDK reads forced away from that device's default (the default itself is the
            device check).

A header is configuration-dependent when a file it includes, directly or not, names a macro some compile
defines, or any FREEINK_, CONFIG_ or SOC_ macro. The others preprocess the same in every configuration, and the
device check compiles them for every device.

Every compile gets what an Arduino-ESP32 build of its device passes: ESP_PLATFORM, ARDUINO_ARCH_ESP32, the
CONFIG_IDF_TARGET_* of the device's MCU family (read from the board headers' FREEINK_MCU_* lines) and the -D flags of
platformio.sample.ini's [base]. A compile identical to an earlier one is skipped. A build with no device is not
checked: BoardConfig.h stops it with an #error by design.

  python3 tools/test/build_matrix.py                      every check
  python3 tools/test/build_matrix.py device cap           some kinds
  python3 tools/test/build_matrix.py --cxx clang++ --stdlib libc++
  python3 tools/test/build_matrix.py --list               the compiles, without running them
  python3 tools/test/build_matrix.py --changed-since origin/main
                                                          alone: only the headers the change can break

A header that cannot compile without the consumer's code or a submodule CI does not fetch is listed in EXCLUDED
with the reason. Stubs declare only what the SDK uses, with the framework's own signatures; a new use of a
framework call needs its declaration there.
"""
from __future__ import annotations

import argparse
import concurrent.futures
import functools
import os
import re
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
STUBS = Path(__file__).resolve().with_name("stubs")
BOARD_CONFIG = ROOT / "libs/hardware/BoardConfig/include/BoardConfig.h"
# Every board's header: its FREEINK_DEVICE_* flag and FREEINK_MCU_* family (see BoardConfig/boards/README.md).
BOARD_HEADERS = sorted(ROOT.glob("libs/hardware/BoardConfig/boards/*/*/include/*Profile.h"))
INCLUDE_GLOBS = ("libs/*/*/include", "libs/hardware/BoardConfig/boards/*/*/include")
SAMPLE_INI = ROOT / "platformio.sample.ini"

# Public headers the matrix does not compile, and why. Paths are relative to the SDK root.
EXCLUDED = {
    "libs/ui/FreeInkUI/include/FreeInkUIGfxRenderer.h": "adapts the consumer's GfxRenderer.h",
    "libs/hardware/BoardConfig/boards/metalio/eink4plus/include/MetalioPlusEpdBoard.h":
        "needs the epdiy submodule (epd_board.h)",
}

# Public headers only some devices may include: the alone check compiles each for its first device; the device,
# env and cap checks include it only for its devices. The reason says where the SDK draws that line.
DEVICE_ONLY = {
    "libs/hardware/BoardConfig/boards/metalio/common/include/MetalioAudio.h": (
        ("METALIO_EINK4",),
        "says 'only include in Metalio audio paths'; AudioManager and Microphone include it under "
        "FREEINK_DEVICE_METALIO_EINK4"),
}

# Public headers compiled alone but never together with the rest, and why.
ALONE_ONLY = {
    "libs/book/ContentProtection/include/ContentMinizConfig.h":
        "renames miniz's symbols for ContentProtection's own sources, and FreeInkBook's epub/MinizConfig.h renames "
        "the same ones differently: a translation unit takes one. Only each library's sources include them.",
}

FLAGS = ["-std=gnu++2a", "-Wall", "-Wextra", "-Werror", "-DARDUINO=1", "-DESP_PLATFORM=1", "-DESP32=1",
         "-DARDUINO_ARCH_ESP32=1"]
# FREEINK_MCU_<family> in BoardConfig.h -> the IDF target macro sdkconfig.h defines for it.
IDF_TARGETS = {"C3": "ESP32C3", "C61": "ESP32C61", "S3": "ESP32S3", "ESP32": "ESP32", "S31": "ESP32S31"}
ALONE_DEVICE = "X4"  # the binding target: ESP32-C3, no PSRAM
CAP_DEVICES = ("X4", "X4PRO")  # one C3 and one S3 board: the capability defaults differ by family
CAP_PROBE = "freeink_cap_probe"
# run.py puts ccache in front of the compiler. Nothing here leaves an object file for it to keep (-fsyntax-only,
# and the precompiled header lives in a temporary folder), so skip it.
COMPILE_ENV = dict(os.environ, CCACHE_DISABLE="1")
ERROR_LINES = 12


@dataclass
class Compile:
    kind: str
    name: str
    headers: list[str]
    defines: list[str]


def include_folders() -> list[Path]:
    return sorted(p for pattern in INCLUDE_GLOBS for p in ROOT.glob(pattern))


def public_headers() -> list[str]:
    headers = []
    for include in include_folders():
        for path in sorted(include.rglob("*")):
            if path.suffix in (".h", ".hpp") and path.is_file():
                rel = path.relative_to(ROOT).as_posix()
                if rel not in EXCLUDED:
                    headers.append(rel)
    return headers


def include_dirs() -> list[str]:
    return [str(STUBS)] + [str(p) for p in include_folders()]


def device_flags() -> list[str]:
    text = "".join(p.read_text(encoding="utf-8") for p in [BOARD_CONFIG, *BOARD_HEADERS])
    return sorted(set(re.findall(r"\bFREEINK_DEVICE_([A-Z0-9_]+)\b", text)))


@functools.cache
def device_families() -> dict[str, str]:
    """Device name -> IDF target, from the `#define FREEINK_MCU_<family> 1` line that each board header has under
    `#if FREEINK_DEVICE_<name>`."""
    families = {}
    for header in BOARD_HEADERS:
        text = header.read_text(encoding="utf-8")
        for device, body in re.findall(r"^#if FREEINK_DEVICE_([A-Z0-9_]+)\n(.*?)^#endif", text,
                                       re.MULTILINE | re.DOTALL):
            for family in re.findall(r"^#define FREEINK_MCU_([A-Z0-9]+) 1$", body, re.MULTILINE):
                if family not in IDF_TARGETS:
                    sys.exit(f"build_matrix.py: {header.name} has MCU family {family}; add its IDF target to "
                             "IDF_TARGETS")
                families[device] = IDF_TARGETS[family]
    # DELINK is an alias the Silkscreen header turns into SILKSCREEN.
    text = "".join(p.read_text(encoding="utf-8") for p in BOARD_HEADERS)
    alias = re.search(r"defined\(FREEINK_DEVICE_DELINK\).*\n#define FREEINK_DEVICE_([A-Z0-9_]+) 1", text)
    if alias and alias.group(1) in families:
        families["DELINK"] = families[alias.group(1)]
    return families


def target_defines(devices: list[str]) -> list[str]:
    targets = {device_families()[d] for d in devices if d in device_families()}
    if len(targets) != 1:
        sys.exit(f"build_matrix.py: cannot tell the MCU family of {devices or 'no device'} from the board headers")
    return [f"-DCONFIG_IDF_TARGET_{targets.pop()}=1"]


@functools.cache
def ini_flags() -> dict[str, list[str]]:
    """Every section of platformio.sample.ini -> its -D flags, following ${X.build_flags} and `extends`. Only the
    active lines count: a commented-out env is not checked."""
    flags_of: dict[str, list[str]] = {}
    extends: dict[str, str] = {}
    sections = []
    section = None
    in_flags = False
    for line in SAMPLE_INI.read_text(encoding="utf-8").splitlines():
        stripped = line.split(";")[0].strip()
        header = re.match(r"^\[(.+)\]$", stripped)
        if header:
            section, in_flags = header.group(1), False
            sections.append(section)
            continue
        if section is None:
            continue
        key = re.match(r"^(build_flags|extends)\s*=\s*(.*)$", stripped)
        if key and key.group(1) == "extends":
            extends[section], in_flags = key.group(2).strip(), False
        elif key:
            in_flags = True
            flags_of[section] = [key.group(2)] if key.group(2) else []
        elif in_flags and line[:1] in (" ", "\t") and stripped:
            flags_of[section].append(stripped)
        elif stripped:
            in_flags = False

    def flags(section: str, seen: tuple = ()) -> list[str]:
        if section in seen:
            sys.exit(f"build_matrix.py: {SAMPLE_INI.name}: build_flags of [{section}] refer to themselves")
        if section not in flags_of:
            return flags(extends[section], seen + (section,)) if section in extends else []
        out = []
        for item in flags_of[section]:
            ref = re.match(r"^\$\{([^.}]+)\.build_flags\}$", item)
            if ref:
                out += flags(ref.group(1), seen + (section,))
            elif item.startswith("-D"):
                out.append("-D" + item[2:].strip())
        return out

    return {s: flags(s) for s in sections}


def env_devices(defines: list[str]) -> list[str]:
    return [m.group(1) for d in defines if (m := re.match(r"-DFREEINK_DEVICE_([A-Z0-9_]+)(=1)?$", d))]


def device_defines(device: str) -> list[str]:
    return [f"-DFREEINK_DEVICE_{device}=1"] + ini_flags().get("base", []) + target_defines([device])


def capability_flags() -> list[str]:
    found = set()
    for path in ROOT.glob("libs/*/*/**/*"):
        if path.suffix in (".h", ".hpp", ".cpp", ".c") and "test" not in path.parts and "third_party" not in path.parts \
                and path.is_file():
            found |= set(re.findall(r"\bFREEINK_CAP_([A-Z0-9_]+)\b", path.read_text(encoding="utf-8", errors="replace")))
    return sorted(found)


def include_closure(path: Path) -> set[Path] | None:
    """The files `path` includes, directly or not, found in the matrix's include folders; None when one of them
    includes through a macro (`#include FOO_H`), which this reading cannot follow."""
    dirs = [Path(d) for d in include_dirs()]
    seen: set[Path] = set()
    todo = [path.resolve()]
    while todo:
        current = todo.pop()
        if current in seen:
            continue
        seen.add(current)
        text = current.read_text(encoding="utf-8", errors="replace")
        if re.search(r"^\s*#\s*include\s+[^\s<\"]", text, re.MULTILINE):
            return None
        for name in re.findall(r"^\s*#\s*include\s*[<\"]([^>\"]+)[>\"]", text, re.MULTILINE):
            found = next((d / name for d in [current.parent] + dirs if (d / name).is_file()), None)
            if found:
                todo.append(found.resolve())
    return seen


def config_dependent(headers: list[str], compiles: list[Compile]) -> set[str]:
    """The headers whose include closure (stubs included) names a macro some compile defines, or any FREEINK_,
    CONFIG_ or SOC_ macro, anywhere, comments too. Every other header preprocesses the same in every
    configuration, so the device check's compiles cover it; the env and cap checks need only these."""
    names = {d[2:].split("=", 1)[0] for c in compiles for d in c.defines}
    words = re.compile(r"\b(?:FREEINK_\w+|CONFIG_\w+|SOC_\w+|" + "|".join(map(re.escape, sorted(names))) + r")\b")
    texts: dict[Path, bool] = {}
    dependent = set()
    for header in headers:
        closure = include_closure(ROOT / header)
        if closure is None:
            dependent.add(header)
            continue
        for path in closure:
            if path not in texts:
                texts[path] = bool(words.search(path.read_text(encoding="utf-8", errors="replace")))
            if texts[path]:
                dependent.add(header)
                break
    return dependent


def changed_headers(ref: str, headers: list[str]) -> list[str] | None:
    """The public headers a change since `ref` (and in the working tree) can break alone: the changed ones and
    those that include them. None when the change reaches every header: the stubs or this script."""
    def git(*args: str) -> set[str]:
        out = subprocess.run(["git", *args], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        if out.returncode != 0:
            sys.exit(f"build_matrix.py: git {' '.join(args)} failed: {out.stderr.strip()}")
        return {line for line in out.stdout.splitlines() if line}

    files = git("diff", "--name-only", f"{ref}...HEAD") | git("diff", "--name-only", "HEAD") | \
        git("ls-files", "--others", "--exclude-standard")
    if any(f.startswith("tools/test/") for f in files):
        return None
    changed = {(ROOT / f).resolve() for f in files}
    chosen = []
    for header in headers:
        closure = include_closure(ROOT / header)
        if closure is None or closure & changed:
            chosen.append(header)
    return chosen


def together(headers: list[str], devices: list[str]) -> list[str]:
    """The headers one compile for these devices includes together."""
    return [h for h in headers
            if h not in ALONE_ONLY and (h not in DEVICE_ONLY or set(DEVICE_ONLY[h][0]) & set(devices))]


def source_text(headers: list[str]) -> str:
    return "".join(f"#include <{h.split('/include/', 1)[1]}>\n" for h in headers)


def cap_defaults(device: str, headers: list[str], caps: list[str], compiler: list[str], workdir: Path) -> dict:
    """The value each capability takes for the device once every header is in, by asking the preprocessor."""
    probe = "".join(f"#if FREEINK_CAP_{c}\n{CAP_PROBE} {c} 1\n#else\n{CAP_PROBE} {c} 0\n#endif\n" for c in caps)
    source = workdir / f"cap_probe_{device}.cpp"
    source.write_text(source_text(headers) + probe, encoding="utf-8")
    command = compiler + FLAGS + device_defines(device) + [f"-I{d}" for d in include_dirs()] + ["-E", "-P",
                                                                                             str(source)]
    done = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace",
                          env=COMPILE_ENV)
    if done.returncode != 0:
        sys.exit(f"build_matrix.py: the capability probe for {device} does not preprocess:\n{done.stderr[-2000:]}")
    values = dict(re.findall(rf"^{CAP_PROBE} ([A-Z0-9_]+) ([01])$", done.stdout, re.MULTILINE))
    return {c: int(values[c]) for c in caps}


def plan(kinds: set[str], compiler: list[str], workdir: Path, changed_since: str | None) -> tuple[list[Compile], int]:
    """The compiles to run, and how many duplicates of an earlier one were dropped."""
    headers = public_headers()
    for table in (DEVICE_ONLY, ALONE_ONLY):
        for header in table:
            if header not in headers:
                sys.exit(f"build_matrix.py: {header} is listed but is not a public header any more")
    compiles = []
    if "device" in kinds:
        compiles += [Compile("device", d, together(headers, [d]), device_defines(d)) for d in device_flags()]
    variants = []
    if "env" in kinds:
        variants += [Compile("env", name[4:], together(headers, env_devices(flags)),
                             flags + target_defines(env_devices(flags)))
                     for name, flags in ini_flags().items() if name.startswith("env:")]
    if "cap" in kinds:
        caps = capability_flags()
        with concurrent.futures.ThreadPoolExecutor() as pool:
            defaults = dict(zip(CAP_DEVICES, pool.map(
                lambda d: cap_defaults(d, together(headers, [d]), caps, compiler, workdir), CAP_DEVICES)))
        for device in CAP_DEVICES:
            for cap in caps:
                value = 1 - defaults[device][cap]
                variants.append(Compile("cap", f"{device} {cap}={value}", together(headers, [device]),
                                        device_defines(device) + [f"-DFREEINK_CAP_{cap}={value}"]))
    # A variant with a device compile's flags checks a subset of what that compile checks.
    device_keys = {tuple(sorted(c.defines)) for c in compiles}
    variants = [c for c in variants if tuple(sorted(c.defines)) not in device_keys]
    if variants:
        dependent = config_dependent(headers, compiles + variants)
        for c in variants:
            c.headers = [h for h in c.headers if h in dependent]
        compiles += variants
    if "alone" in kinds:
        alone = (changed_headers(changed_since, headers) if changed_since else None)
        for h in headers if alone is None else alone:
            device = DEVICE_ONLY[h][0][0] if h in DEVICE_ONLY else ALONE_DEVICE
            compiles.append(Compile("alone", h, [h], device_defines(device)))
    unique, seen = [], set()
    for c in compiles:
        key = (tuple(c.headers), tuple(sorted(c.defines)))
        if key not in seen:
            seen.add(key)
            unique.append(c)
    return unique, len(compiles) - len(unique)


def precompile_std(compiler: list[str], workdir: Path) -> list[str]:
    """Precompile the standard headers the public headers include, for the together compiles: it halves them.
    The alone check never takes it, since a header that forgets <cstdint> must fail there. Returns the flags
    that use it, or none when the compiler cannot build it; the compiler also reads the header textually,
    as if nothing were precompiled, whenever the precompiled one does not fit a compile's flags."""
    names = set()
    for header in public_headers():
        names |= set(re.findall(r"^#include <([a-z_]+)>", (ROOT / header).read_text(encoding="utf-8"), re.MULTILINE))
    header = workdir / "matrix_std.hpp"
    header.write_text("".join(f"#include <{n}>\n" for n in sorted(names)), encoding="utf-8")
    version = subprocess.run(compiler + ["--version"], stdout=subprocess.PIPE, text=True, errors="replace",
                             env=COMPILE_ENV).stdout
    output = header.with_name(header.name + (".pch" if "clang" in version else ".gch"))
    done = subprocess.run(compiler + FLAGS + ["-x", "c++-header", str(header), "-o", str(output)],
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", env=COMPILE_ENV)
    if done.returncode != 0:
        print(f"build matrix: no precompiled standard headers ({done.stdout.strip()[:300]})")
        return []
    return ["-include", str(header)]


def run_one(item: Compile, compiler: list[str], workdir: Path, pch: list[str]) -> tuple[Compile, bool, str]:
    name = re.sub(r"[^A-Za-z0-9]+", "_", f"{item.kind}_{item.name}")
    source = workdir / f"{name}.cpp"
    source.write_text(source_text(item.headers), encoding="utf-8")
    command = compiler + FLAGS + ["-fsyntax-only"] + ([] if item.kind == "alone" else pch) + item.defines + \
        [f"-I{d}" for d in include_dirs()] + [str(source)]
    done = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
                          env=COMPILE_ENV)
    return item, done.returncode == 0, done.stdout


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    # No `choices`: Python 3.12 checks an empty nargs="*" default against them and refuses it.
    parser.add_argument("kinds", nargs="*", metavar="{alone,device,env,cap}", help="which checks (default: all)")
    parser.add_argument("--cxx", default=os.environ.get("CXX", "c++"), help="the compiler (default: $CXX or c++)")
    parser.add_argument("--stdlib", choices=("libstdc++", "libc++"), help="clang's standard library")
    parser.add_argument("--jobs", "-j", type=int, default=os.cpu_count() or 4)
    parser.add_argument("--list", action="store_true", help="list the compiles and exit")
    parser.add_argument("--verbose", "-v", action="store_true", help="print every compile, not only failures")
    parser.add_argument("--changed-since", metavar="REF", default=os.environ.get("HOST_TESTS_CHANGED_SINCE") or None,
                        help="the alone check compiles only the headers a change since REF can break (default: "
                             "$HOST_TESTS_CHANGED_SINCE, which run.py --changed-since sets); the rest runs whole")
    args = parser.parse_args()

    every = ("alone", "device", "env", "cap")
    unknown = [k for k in args.kinds if k not in every]
    if unknown:
        parser.error(f"unknown check {unknown[0]!r}: choose from {', '.join(every)}")
    kinds = set(args.kinds or every)
    compiler = [args.cxx] + ([f"-stdlib={args.stdlib}"] if args.stdlib else [])
    start = time.monotonic()
    failed = []
    with tempfile.TemporaryDirectory(prefix="freeink-build-matrix-") as tmp:
        compiles, duplicates = plan(kinds, compiler, Path(tmp), args.changed_since)
        if args.list:
            for c in compiles:
                print(f"{c.kind:7} {c.name:40} {' '.join(c.defines)}")
            print(f"{len(compiles)} compiles ({duplicates} duplicates dropped)")
            return 0
        pch = precompile_std(compiler, Path(tmp)) if any(c.kind != "alone" for c in compiles) else []
        # The together compiles take ~3x an alone one; plan() lists them first so the pool ends on short work.
        with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
            futures = [pool.submit(run_one, c, compiler, Path(tmp), pch) for c in compiles]
            for future in concurrent.futures.as_completed(futures):
                item, ok, output = future.result()
                if not ok:
                    failed.append((item, output))
                    print(f"FAIL {item.kind} {item.name} {' '.join(item.defines)}")
                    errors = [l for l in output.splitlines() if "error" in l or l.startswith(" ")]
                    print("\n".join("    " + l for l in errors[:ERROR_LINES]), flush=True)
                elif args.verbose:
                    print(f"ok   {item.kind} {item.name}", flush=True)
    seconds = time.monotonic() - start
    by_kind = {k: sum(c.kind == k for c in compiles) for k in sorted(kinds)}
    summary = ", ".join(f"{n} {k}" for k, n in by_kind.items())
    if duplicates:
        summary += f"; {duplicates} duplicates dropped"
    if args.changed_since and "alone" in kinds:
        summary += f"; alone: the headers changed since {args.changed_since} and their includers"
    if failed:
        print(f"build matrix: {len(failed)} of {len(compiles)} compiles failed ({summary}) in {seconds:.0f} s")
        return 1
    print(f"build matrix: all {len(compiles)} compiles passed ({summary}) in {seconds:.0f} s")
    return 0


if __name__ == "__main__":
    sys.exit(main())
