#!/usr/bin/env python3
# vibe-player
# cmake/tidy_changed.py
#
# Runs clang-tidy on the source files a branch changes, for the tidy-changed
# target:  tidy_changed.py SOURCE_DIR COMMAND...
# where COMMAND is run-clang-tidy with its options; the files are added to it.
#
# "Changed" is compared with the point where the branch left main, or with the
# commit in TIDY_BASE if that is set, and includes uncommitted changes. A source
# file also counts as changed if it includes a changed header, directly or
# through other headers. A change to a file that affects every result, such as
# .clang-tidy, checks all of them.
#
# Copyright (c) 2026 Rick Weyrauch
# SPDX-License-Identifier: MIT

import os
import re
import subprocess
import sys
from pathlib import Path

CODE_DIRS = ("common", "list", "player", "tui_player", "tests")
CHECK_ALL = {".clang-tidy", "CMakeLists.txt", "cmake/tidy_changed.py",
             ".github/workflows/tests.yml"}
INCLUDE = re.compile(r'^\s*#\s*include\s*["<]([^">]+)[">]', re.MULTILINE)


def git(root, *args):
    result = subprocess.run(["git", "-C", str(root), *args], check=True,
                            stdout=subprocess.PIPE, text=True)
    return result.stdout


def changed_files(root):
    base = os.environ.get("TIDY_BASE") or git(root, "merge-base", "main", "HEAD").strip()
    # -z leaves unusual names unquoted; --no-renames lists a renamed file's old
    # name too, so files that still include it are checked
    changed = git(root, "diff", "-z", "--name-only", "--no-renames", base, "--")
    untracked = git(root, "ls-files", "-z", "--others", "--exclude-standard")
    return {name for name in (changed + untracked).split("\0") if name}


def files_to_check(root, changed):
    """The .cpp files to check, relative to root."""
    code = [path for folder in CODE_DIRS for path in (root / folder).rglob("*")
            if path.suffix in (".cpp", ".h")]
    sources = {str(path.relative_to(root)) for path in code if path.suffix == ".cpp"}
    if changed & CHECK_ALL:
        return sources

    # Includes are matched by file name alone. Two headers with the same name
    # would only mean checking a few files too many.
    includes = {str(path.relative_to(root)):
                {Path(name).name for name in INCLUDE.findall(path.read_text(encoding="utf-8"))}
                for path in code}
    affected = {name for name in changed
                if name.startswith(tuple(folder + "/" for folder in CODE_DIRS))
                and name.endswith((".cpp", ".h"))}
    while True:
        names = {Path(name).name for name in affected}
        more = {name for name, included in includes.items() if included & names} - affected
        if not more:
            return affected & sources
        affected |= more


def main():
    root = Path(sys.argv[1]).resolve()
    command = sys.argv[2:]
    files = sorted(files_to_check(root, changed_files(root)))
    if not files:
        print("No C++ source files are affected by the changes")
        return 0
    print(f"Checking {len(files)} source file(s):", *files, sep="\n  ", flush=True)
    # run-clang-tidy takes regular expressions that match full paths
    patterns = [f"^{re.escape(str(root / name))}$" for name in files]
    return subprocess.run(command + patterns, check=False).returncode


if __name__ == "__main__":
    sys.exit(main())
