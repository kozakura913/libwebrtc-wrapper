#!/usr/bin/env python3
"""Reject standard library types in public headers changed by this fork.

libwebrtc.so is built with libc++ (use_custom_libcxx=true) while the flutter
plugin is built with the system libstdc++. A std::function, std::string or
container that crosses the library boundary is read with the other standard
library's layout and crashes at runtime; virtual functions hide that mismatch
from the linker. Public headers changed by this fork may therefore only
exchange POD types and ref-counted interfaces (RefCountInterface +
scoped_refptr).

The check scans the '+' lines under include/ that the working tree adds
relative to ``wrapper_base_commit`` in VERSIONS.

Usage:
  scripts/check_wrapper_api.py
"""

from __future__ import annotations

import json
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve()
REPO_ROOT = HERE.parents[1]
VERSIONS_PATH = REPO_ROOT / "VERSIONS"

FORBIDDEN = re.compile(
    r"\bstd::(function|string|vector|map|unordered_map|set|optional|"
    r"shared_ptr|unique_ptr|deque|list|pair)\b")


def check_diff(base: str) -> list[str]:
    output = subprocess.check_output(
        ["git", "-C", str(REPO_ROOT), "diff", "--unified=0", base,
         "--", "include/"],
        text=True)
    failures = []
    target = ""
    in_include = False
    for line in output.splitlines():
        if line.startswith("+++ b/"):
            target = line[6:]
            in_include = target.startswith("include/")
            continue
        if not in_include or not line.startswith("+"):
            continue
        code = line[1:].lstrip()
        if code.startswith(("//", "*", "/*")):
            continue
        match = FORBIDDEN.search(code)
        if match:
            failures.append(f"{match.group(0)} in {target}: {code}")
    return failures


def main() -> int:
    versions = json.loads(VERSIONS_PATH.read_text())
    base = versions.get("wrapper_base_commit", "")
    if not base:
        print("VERSIONS must define wrapper_base_commit", file=sys.stderr)
        return 1
    try:
        subprocess.check_call(
            ["git", "-C", str(REPO_ROOT), "cat-file", "-e",
             f"{base}^{{commit}}"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except subprocess.CalledProcessError:
        print(f"wrapper base commit not available: {base}", file=sys.stderr)
        return 1

    failures = check_diff(base)
    if failures:
        print("the patched public headers may not use standard library "
              "types:", file=sys.stderr)
        for failure in failures:
            print(f"  {failure}", file=sys.stderr)
        return 1
    print("ok: no standard library types in changed include/ headers")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
