#!/usr/bin/env python3
"""Verifies that APP STRUCTURE.md lists exactly the files in the scanned folders.

Scanned roots: include/, src/, assets/shaders/, scripts/, tests/.
A file counts as mentioned when the document contains its full path (for
example inside backticks). Mentions that point at something which is not a
file on disk fail too, so planned paths must be written as folders until the
file exists.

Exit code 0 when the document and the repository agree, 1 otherwise (the
differences are printed). Standard library only, no external dependencies.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOTS = ("include", "src", "assets/shaders", "scripts", "tests")
DOCUMENT = "APP STRUCTURE.md"
# Only file-like mentions count: a scanned root, a path, and a known extension.
EXTENSIONS = frozenset({
    "c", "cpp", "fbx", "h", "hlsl", "hpp", "json", "md", "png", "ps1", "py",
    "sc", "txt",
})
MENTION = re.compile(
    r"(?:" + "|".join(re.escape(root) for root in ROOTS) + r")/[A-Za-z0-9_./-]+")


def repository_root() -> Path:
    return Path(__file__).resolve().parent.parent


def existing_files(root: Path) -> set[str]:
    files: set[str] = set()
    for name in ROOTS:
        folder = root / name
        if not folder.is_dir():
            continue
        for path in folder.rglob("*"):
            if path.is_file():
                files.add(path.relative_to(root).as_posix())
    return files


def mentioned_files(text: str) -> set[str]:
    mentions: set[str] = set()
    for match in MENTION.finditer(text):
        value = match.group(0).rstrip("./")
        last = value.rsplit("/", 1)[-1]
        if "." not in last:
            continue
        if last.rsplit(".", 1)[-1].lower() not in EXTENSIONS:
            continue
        mentions.add(value)
    return mentions


def main() -> int:
    root = repository_root()
    document = root / DOCUMENT
    if not document.is_file():
        print(f"error: {DOCUMENT} is missing", file=sys.stderr)
        return 1
    existing = existing_files(root)
    mentioned = mentioned_files(document.read_text(encoding="utf-8"))
    missing_from_document = sorted(existing - mentioned)
    missing_on_disk = sorted(mentioned - existing)
    if not missing_from_document and not missing_on_disk:
        print(f"{DOCUMENT} matches {len(existing)} files under {', '.join(ROOTS)}.")
        return 0
    if missing_from_document:
        print("Files in the repository but not in the document:")
        for value in missing_from_document:
            print(f"  {value}")
    if missing_on_disk:
        print("Files in the document but not in the repository:")
        for value in missing_on_disk:
            print(f"  {value}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
