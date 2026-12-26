#!/usr/bin/env python3
"""Build and run the native tests for the encoded relay detach path.

The tests compile the wrapper sources from this checkout together with a small
test against the stage A bundle, so they exercise the code that ships in
libwebrtc.so. They drive the receiver wrapper directly instead of setting up a
peer connection, so they also run on a machine without an audio device (the
wrapper's peer connection factory aborts when the ALSA device module cannot be
initialized). Each test file documents its own checks in its header.

Usage:
  scripts/relay_detach_test.py
  scripts/relay_detach_test.py --test contract
"""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve()
SCRIPTS_DIR = HERE.parent
REPO_ROOT = SCRIPTS_DIR.parent
sys.path.insert(0, str(SCRIPTS_DIR))

import stage_b

TESTS = {
    "contract": REPO_ROOT / "tests" / "relay_detach_contract_test.cc",
    "passthrough": REPO_ROOT / "tests" / "relay_detach_passthrough_test.cc",
    "passthrough-rate": REPO_ROOT / "tests" / "passthrough_rate_test.cc",
    "av1-scalability": REPO_ROOT / "tests" / "av1_scalability_mode_test.cc",
    "preview": REPO_ROOT / "tests" / "relay_preview_test.cc",
}


def wrapper_state_hash(wrapper: Path) -> str:
    """Identify the wrapper sources so a stale object cache is not reused."""
    commit = subprocess.check_output(
        ["git", "-C", str(wrapper), "rev-parse", "HEAD"], text=True).strip()
    diff = subprocess.check_output(
        ["git", "-C", str(wrapper), "diff", "--binary", "HEAD"], text=True)
    digest = hashlib.sha256()
    digest.update(commit.encode())
    digest.update(b"\0")
    digest.update(diff.encode())
    return digest.hexdigest()


def compile_wrapper_objects(wrapper: Path, bundle: Path, compile_flags: dict,
                            obj_dir: Path) -> list[Path]:
    """Compile the wrapper once; both tests link the same objects."""
    marker = obj_dir / "wrapper.sha256"
    hashes = wrapper_state_hash(wrapper)
    test_names = {path.stem for path in TESTS.values()}
    objects = [item for item in sorted(obj_dir.glob("*.o"))
               if item.stem not in test_names]
    if objects and marker.is_file() and marker.read_text() == hashes:
        print(f"reusing wrapper objects in {obj_dir}", flush=True)
        return objects
    objects = stage_b.compile_wrapper(wrapper, bundle, compile_flags, obj_dir)
    obj_dir.mkdir(parents=True, exist_ok=True)
    marker.write_text(hashes)
    return objects


def build_test(wrapper: Path, bundle: Path, compile_flags: dict,
               link_flags: dict, objects: list[Path], test_source: Path,
               obj_dir: Path, executable: Path) -> Path:
    obj_dir.mkdir(parents=True, exist_ok=True)

    # The tests include wrapper headers from src/ as well as the public API.
    arguments = stage_b.compile_arguments(wrapper, bundle, compile_flags)
    arguments = stage_b.prune_unknown_options(arguments, test_source)
    test_object = obj_dir / (test_source.stem + ".o")
    stage_b.run_with_unknown_option_retry(
        arguments + [f"-I{wrapper / 'src'}", "-c", str(test_source),
                     "-o", str(test_object)])

    stage_b.link_wrapper(wrapper, bundle, compile_flags, link_flags,
                         objects + [test_object], executable, shared=False)
    return executable


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-dir",
                        default=str(stage_b.CACHE_DIR / "relay-detach-test"))
    parser.add_argument("--bundle", default="",
                        help="local stage A bundle archive (skips the download)")
    parser.add_argument("--test", choices=sorted(TESTS), default="",
                        help="run only this test (default: all that build)")
    parser.add_argument("--keep", action="store_true",
                        help="keep the build directory")
    args = parser.parse_args()

    versions = json.loads((REPO_ROOT / "VERSIONS").read_text())
    bundle_archive = stage_b.fetch_bundle(versions, args.bundle)
    bundle = stage_b.extract_bundle(bundle_archive, versions)
    flags_dir = bundle / "flags"
    compile_flags = json.loads((flags_dir / "compile.json").read_text())
    link_flags = json.loads((flags_dir / "link.json").read_text())

    work = Path(args.work_dir).resolve() / "whip-relay-poc"
    if work.exists() and not args.keep:
        shutil.rmtree(work)
    wrapper = REPO_ROOT

    names = [args.test] if args.test else sorted(TESTS)
    objects = compile_wrapper_objects(wrapper, bundle, compile_flags,
                                      work / "obj")
    failures = []
    for name in names:
        executable = work / "out" / f"{name}_test"
        executable.parent.mkdir(parents=True, exist_ok=True)
        print(f"building {name} against {wrapper}", flush=True)
        build_test(wrapper, bundle, compile_flags, link_flags, objects,
                   TESTS[name], work / "obj", executable)
        result = subprocess.run([str(executable)], text=True,
                                stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT)
        print(result.stdout, flush=True)
        if result.returncode != 0:
            print(f"{name}: exit code {result.returncode}", flush=True)
            failures.append(name)
        else:
            print(f"{name}: passed", flush=True)

    if failures:
        print("failed tests: " + ", ".join(failures))
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
