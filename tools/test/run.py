#!/usr/bin/env python3
"""Run the SDK's host test suites, the runners listed in tools/test/suites.toml, in parallel.

  python3 tools/test/run.py                         every suite
  python3 tools/test/run.py FreeInkDisplay network  by suite id, library or area (the folder under libs/)
  python3 tools/test/run.py --changed-since origin/main
                                                    the suites a change can affect: its library changed, or a
                                                    library its runner names, or a file its `watches` match, or
                                                    tools/test itself. Each suite gets the ref in
                                                    HOST_TESTS_CHANGED_SINCE and may narrow itself to the change.
  python3 tools/test/run.py --list                  the suites, what they need and which libraries they build
  python3 tools/test/run.py --check                 every runner is listed, and every listed runner exists

A suite ends in one of four states. PASS. FAIL: the runner exited non-zero. ERROR: it timed out, or exited 0
without printing its `expect` text, so it tested nothing. SKIP: something in its `needs` is missing, and the
runner was never started. Exit status 1 on any FAIL or ERROR; with --require-all also on any SKIP that the
manifest's ci_allowed_skips does not list.

Compiling is most of a suite's time. Where ccache is installed, every runner's compiler goes through it.
"""
from __future__ import annotations

import argparse
import concurrent.futures
import fnmatch
import importlib.util
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from dataclasses import dataclass, field
from pathlib import Path

if sys.version_info < (3, 11):
    sys.exit("tools/test/run.py needs Python 3.11 or newer (tomllib)")
import tomllib  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = Path(__file__).resolve().with_name("suites.toml")
CACHE = ROOT / ".cache" / "host-tests"
RUNNER_GLOBS = ("libs/*/*/test/host/run*.sh", "libs/*/*/test/host/run*.py")
# A change under these selects every suite for --changed-since.
SELECT_ALL = ("tools/test/", ".github/workflows/host-tests.yml")
FAILURE_TAIL_LINES = 40


@dataclass
class Suite:
    id: str
    cmd: list[str]
    expect: str
    needs: list[str]
    note: str
    timeout: int
    area: str
    lib: str
    deps: set[str] = field(default_factory=set)
    watches: list[str] = field(default_factory=list)


@dataclass
class Result:
    suite: Suite
    state: str  # PASS, FAIL, ERROR, SKIP
    seconds: float = 0.0
    reason: str = ""
    output: str = ""
    log: Path | None = None


def load_manifest() -> tuple[dict, list[Suite]]:
    data = tomllib.loads(MANIFEST.read_text(encoding="utf-8"))
    settings = data.get("settings", {})
    libraries = {p.name for p in ROOT.glob("libs/*/*") if p.is_dir()}
    suites = []
    for entry in data.get("suite", []):
        cmd = list(entry["cmd"])
        parts = Path(cmd[1]).parts
        area, lib = (parts[1], parts[2]) if parts[0] == "libs" and len(parts) > 2 else (parts[0], parts[0])
        script = ROOT / cmd[1]
        text = script.read_text(encoding="utf-8", errors="replace") if script.is_file() else ""
        deps = {name for name in libraries if name != lib and re.search(rf"\b{re.escape(name)}\b", text)}
        suites.append(Suite(id=entry["id"], cmd=cmd, expect=entry.get("expect", ""), needs=list(entry.get("needs", [])),
                            note=entry.get("note", ""), timeout=int(entry.get("timeout", settings.get("timeout_seconds", 600))),
                            area=area, lib=lib, deps=deps, watches=list(entry.get("watches", []))))
    return settings, suites


def check_manifest(settings: dict, suites: list[Suite]) -> list[str]:
    problems = []
    listed = {s.cmd[1] for s in suites}
    for pattern in RUNNER_GLOBS:
        for path in sorted(ROOT.glob(pattern)):
            rel = path.relative_to(ROOT).as_posix()
            if rel not in listed:
                problems.append(f"{rel}: a runner with no entry in tools/test/suites.toml")
    ids = [s.id for s in suites]
    for suite in suites:
        if ids.count(suite.id) > 1:
            problems.append(f"{suite.id}: listed more than once")
        if suite.cmd[0] not in ("python", "sh"):
            problems.append(f"{suite.id}: cmd must start with \"python\" or \"sh\", not {suite.cmd[0]!r}")
        if not (ROOT / suite.cmd[1]).is_file():
            problems.append(f"{suite.id}: {suite.cmd[1]} does not exist")
        if not suite.expect:
            problems.append(f"{suite.id}: no expect text, so a runner that tests nothing would pass")
    for skip in settings.get("ci_allowed_skips", []):
        if skip not in ids:
            problems.append(f"ci_allowed_skips names {skip!r}, which is not a suite")
    return sorted(set(problems))


def missing_needs(suite: Suite) -> list[str]:
    missing = []
    for need in ([suite.cmd[0]] if suite.cmd[0] == "sh" else []) + suite.needs:
        if need.startswith("py:"):
            ok = importlib.util.find_spec(need[3:]) is not None
        elif need.startswith("env:"):
            ok = bool(os.environ.get(need[4:]))
        else:
            ok = shutil.which(need) is not None
        if not ok:
            missing.append(need)
    return missing


def changed_files(ref: str) -> set[str] | None:
    """The files the branch and the working tree change; None: every suite."""
    def git(*args: str) -> list[str]:
        out = subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True)
        if out.returncode != 0:
            sys.exit(f"git {' '.join(args)} failed: {out.stderr.strip()}")
        return [line for line in out.stdout.splitlines() if line]

    files = set(git("diff", "--name-only", f"{ref}...HEAD"))
    files |= set(git("diff", "--name-only", "HEAD"))
    files |= set(git("ls-files", "--others", "--exclude-standard"))
    if any(f.startswith(SELECT_ALL) for f in files):
        return None
    return files


def affected(suite: Suite, files: set[str]) -> bool:
    """The change reaches the suite: its library or one its runner names (the top-level folder outside libs/),
    or a file one of its `watches` patterns matches."""
    touched = set()
    for f in files:
        parts = f.split("/")
        touched.add(parts[2] if parts[0] == "libs" and len(parts) > 2 else parts[0])
    return suite.lib in touched or bool(suite.deps & touched) or \
        any(fnmatch.fnmatchcase(f, pattern) for f in files for pattern in suite.watches)


def select(suites: list[Suite], names: list[str]) -> list[Suite]:
    if not names:
        return suites
    chosen = []
    for name in names:
        key = name.lower()
        hits = [s for s in suites if key in (s.id.lower(), s.lib.lower(), s.area.lower())]
        if not hits:
            sys.exit(f"no suite, library or area is called {name!r} (see --list)")
        chosen += [s for s in hits if s not in chosen]
    return chosen


def ccache_shim() -> Path | None:
    """A folder of compiler names that point at ccache, for the front of PATH: ccache then calls the real one."""
    ccache = shutil.which("ccache")
    if not ccache:
        return None
    shim = CACHE / "ccache-bin"
    shim.mkdir(parents=True, exist_ok=True)
    for name in ("cc", "c++", "gcc", "g++", "clang", "clang++"):
        link = shim / name
        if link.is_symlink() and os.readlink(link) == ccache:
            continue
        link.unlink(missing_ok=True)
        link.symlink_to(ccache)
    return shim


def first_line(cmd: list[str], env: dict) -> str:
    try:
        out = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=60)
    except (OSError, subprocess.TimeoutExpired):
        return ""
    lines = (out.stdout or out.stderr).splitlines()
    return lines[0].strip() if out.returncode == 0 and lines else ""


class Runner:
    def __init__(self, env: dict, run_root: Path, log_dir: Path):
        self.env = env
        self.run_root = run_root
        self.log_dir = log_dir
        self.lock = threading.Lock()
        self.running: set[subprocess.Popen] = set()

    def command(self, suite: Suite) -> list[str]:
        interpreter = sys.executable if suite.cmd[0] == "python" else shutil.which("sh")
        return [interpreter, str(ROOT / suite.cmd[1]), *suite.cmd[2:]]

    @staticmethod
    def kill(proc: subprocess.Popen) -> None:
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass

    def run(self, suite: Suite) -> Result:
        missing = missing_needs(suite)
        if missing:
            reason = "needs " + ", ".join(missing) + (f": {suite.note}" if suite.note else "")
            return Result(suite, "SKIP", reason=reason)
        # A fresh temporary folder per suite: two runners build into fixed paths under TMPDIR.
        tmp = Path(tempfile.mkdtemp(prefix=re.sub(r"[^A-Za-z0-9]+", "-", suite.id) + "-", dir=self.run_root))
        env = dict(self.env, TMPDIR=str(tmp), TMP=str(tmp), TEMP=str(tmp))
        start = time.monotonic()
        proc = subprocess.Popen(self.command(suite), cwd=ROOT, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, start_new_session=True)
        with self.lock:
            self.running.add(proc)
        timed_out = False
        try:
            out, _ = proc.communicate(timeout=suite.timeout)
        except subprocess.TimeoutExpired:
            timed_out = True
            self.kill(proc)
            out, _ = proc.communicate()
        finally:
            with self.lock:
                self.running.discard(proc)
        seconds = time.monotonic() - start
        shutil.rmtree(tmp, ignore_errors=True)
        text = out.decode("utf-8", errors="replace")
        log = self.log_dir / (re.sub(r"[^A-Za-z0-9.-]+", "_", suite.id) + ".log")
        log.write_text(text, encoding="utf-8")
        if timed_out:
            state, reason = "ERROR", f"timed out after {suite.timeout} s"
        elif proc.returncode != 0:
            state, reason = "FAIL", f"exit status {proc.returncode}"
        elif suite.expect not in text:
            state, reason = "ERROR", f"exit 0, but the output lacks {suite.expect!r}: did it test anything?"
        else:
            state, reason = "PASS", ""
        return Result(suite, state, seconds, reason, text, log)

    def stop_all(self) -> None:
        with self.lock:
            for proc in list(self.running):
                self.kill(proc)


def tail(text: str, lines: int) -> str:
    return "\n".join("    " + line for line in text.rstrip().splitlines()[-lines:])


def github(results: list[Result], wall: float, budget: float, suite_budget: float, header: list[str]) -> None:
    if os.environ.get("GITHUB_ACTIONS") != "true":
        return
    for r in results:
        if r.state in ("FAIL", "ERROR"):
            print(f"::error title=Host test {r.suite.id}::{r.state}: {r.reason}")
        elif r.state == "PASS" and r.seconds > suite_budget:
            print(f"::warning title=Slow host test {r.suite.id}::{r.seconds:.0f} s, over the {suite_budget:.0f} s "
                  f"a suite may take")
    if wall > budget:
        print(f"::warning title=Host tests over budget::{wall:.0f} s wall, over the {budget:.0f} s limit")
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if not summary:
        return
    rows = ["| Suite | Result | Seconds | Note |", "|---|---|---|---|"]
    order = {"FAIL": 0, "ERROR": 1, "SKIP": 2, "PASS": 3}
    for r in sorted(results, key=lambda r: (order[r.state], -r.seconds)):
        rows.append(f"| `{r.suite.id}` | {r.state} | {r.seconds:.1f} | {r.reason} |")
    with open(summary, "a", encoding="utf-8") as f:
        f.write("### Host tests\n\n" + "\n".join(f"- {h}" for h in header) +
                f"\n- {wall:.0f} s wall (limit {budget:.0f} s)\n\n" + "\n".join(rows) + "\n")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("names", nargs="*", help="suite ids, libraries or areas (default: every suite)")
    parser.add_argument("--changed-since", metavar="REF",
                        help="only the suites a change since REF (and in the working tree) can affect")
    parser.add_argument("--list", action="store_true", help="list the suites and exit")
    parser.add_argument("--check", action="store_true", help="check the manifest against the runners and exit")
    parser.add_argument("--jobs", "-j", type=int, default=os.cpu_count() or 4, help="suites at once (default: CPUs)")
    parser.add_argument("--no-ccache", action="store_true", help="compile without ccache even if it is installed")
    parser.add_argument("--require-all", action="store_true",
                        help="a SKIP fails the run unless ci_allowed_skips lists it (CI)")
    args = parser.parse_args()

    settings, suites = load_manifest()
    budget = float(settings.get("budget_seconds", 300))
    suite_budget = float(settings.get("suite_budget_seconds", 60))
    allowed_skips = set(settings.get("ci_allowed_skips", []))

    if args.check:
        problems = check_manifest(settings, suites)
        for p in problems:
            print(p)
        print(f"{len(suites)} suites listed; " + (f"{len(problems)} problems" if problems else "manifest complete"))
        return 1 if problems else 0

    chosen = select(suites, args.names)
    if args.changed_since:
        files = changed_files(args.changed_since)
        if files is not None:
            chosen = [s for s in chosen if affected(s, files)]

    if args.list:
        for s in chosen:
            extra = f"  needs: {', '.join(s.needs)}" if s.needs else ""
            deps = f"  also builds: {', '.join(sorted(s.deps))}" if s.deps else ""
            print(f"{s.id:34} {s.area:9}{extra}{deps}")
        return 0
    if not chosen:
        print("No suite to run: the change touches no library a suite builds.")
        return 0

    env = dict(os.environ)
    if args.changed_since:
        env["HOST_TESTS_CHANGED_SINCE"] = args.changed_since
    header = []
    shim = None if args.no_ccache else ccache_shim()
    if shim:
        env["PATH"] = str(shim) + os.pathsep + env.get("PATH", "")
        # Runners compile from absolute paths and random temporary folders; relative paths make hits possible.
        env.setdefault("CCACHE_BASEDIR", str(ROOT))
        env.setdefault("CCACHE_NOHASHDIR", "1")
        header.append("ccache: on")
    else:
        header.append("ccache: off" + ("" if args.no_ccache else " (not installed)"))
    compiler = first_line(["c++", "--version"], env)
    header.insert(0, f"compiler: {compiler or 'c++ not found on PATH'}")
    CACHE.mkdir(parents=True, exist_ok=True)
    log_dir = CACHE / "logs"
    log_dir.mkdir(exist_ok=True)
    durations_file = CACHE / "durations.json"
    try:
        durations = json.loads(durations_file.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        durations = {}
    # Longest first, from the last run's times; a suite never timed counts as long.
    chosen.sort(key=lambda s: -durations.get(s.id, float("inf")))

    print(" | ".join(header) + f" | {len(chosen)} suites, {args.jobs} at once")
    run_root = Path(tempfile.mkdtemp(prefix="freeink-host-tests-"))
    runner = Runner(env, run_root, log_dir)
    results: list[Result] = []
    start = time.monotonic()
    try:
        with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
            futures = [pool.submit(runner.run, s) for s in chosen]
            for future in concurrent.futures.as_completed(futures):
                r = future.result()
                results.append(r)
                slow = "  (slow)" if r.state == "PASS" and r.seconds > suite_budget else ""
                print(f"{r.state:5} {r.seconds:6.1f} s  {r.suite.id}{slow}"
                      + (f"  {r.reason}" if r.reason else ""), flush=True)
                if r.state in ("FAIL", "ERROR"):
                    print(tail(r.output, FAILURE_TAIL_LINES))
                    print(f"    full output: {r.log}", flush=True)
    except KeyboardInterrupt:
        runner.stop_all()
        raise
    finally:
        shutil.rmtree(run_root, ignore_errors=True)
    wall = time.monotonic() - start

    for r in results:
        if r.state in ("PASS", "FAIL"):
            durations[r.suite.id] = round(r.seconds, 1)
    durations_file.write_text(json.dumps(durations, indent=1, sort_keys=True) + "\n", encoding="utf-8")

    count = {state: sum(r.state == state for r in results) for state in ("PASS", "FAIL", "ERROR", "SKIP")}
    skips = [r for r in results if r.state == "SKIP"]
    refused = [r for r in skips if r.suite.id not in allowed_skips] if args.require_all else []
    print()
    for r in sorted(skips, key=lambda r: r.suite.id):
        print(f"skipped {r.suite.id}: {r.reason}" + ("  <- not allowed with --require-all" if r in refused else ""))
    slowest = sorted((r for r in results if r.state != "SKIP"), key=lambda r: -r.seconds)[:5]
    if slowest:
        print("slowest: " + ", ".join(f"{r.suite.id} {r.seconds:.0f} s" for r in slowest))
    over = [r for r in results if r.state == "PASS" and r.seconds > suite_budget]
    if over:
        print(f"over the {suite_budget:.0f} s a suite may take: " + ", ".join(r.suite.id for r in over))
    print(f"{count['PASS']} passed, {count['FAIL']} failed, {count['ERROR']} errors, {count['SKIP']} skipped "
          f"in {wall:.0f} s" + (f" (over the {budget:.0f} s limit)" if wall > budget else ""))
    github(results, wall, budget, suite_budget, header)
    return 1 if count["FAIL"] or count["ERROR"] or refused else 0


if __name__ == "__main__":
    sys.exit(main())
