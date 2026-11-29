#!/usr/bin/env python3
"""Merge clib/include and kernel uapi headers into a single include directory.

Resolves `#include_next <...>` directives in clib headers by inlining the
matching header from the uapi directory, preserving all macros, `#ifdef`s,
and include guards.
"""

import re
import shutil
import sys
from pathlib import Path

INCLUDE_NEXT_RE = re.compile(r'^\s*#\s*include_next\s*[<"]([^>"]+)[>"]\s*$')

def merge_headers(clib_dir: Path, uapi_dir: Path, out_dir: Path) -> None:
    if out_dir.exists():
        shutil.rmtree(out_dir)

    shutil.copytree(uapi_dir, out_dir)

    for src_file in sorted(clib_dir.rglob("*")):
        rel_path = src_file.relative_to(clib_dir)
        dst_file = out_dir / rel_path

        if src_file.is_dir():
            dst_file.mkdir(parents=True, exist_ok=True)
            continue

        dst_file.parent.mkdir(parents=True, exist_ok=True)
        lines = src_file.read_text(encoding="utf-8").splitlines(keepends=True)
        out_lines: list[str] = []

        for line in lines:
            match = INCLUDE_NEXT_RE.match(line)
            if match:
                next_header = match.group(1)
                uapi_file = uapi_dir / next_header
                if not uapi_file.is_file():
                    raise FileNotFoundError(
                        f"{src_file}: #include_next <{next_header}> not found in {uapi_dir}"
                    )
                uapi_text = uapi_file.read_text(encoding="utf-8")
                if not uapi_text.endswith("\n"):
                    uapi_text += "\n"
                out_lines.append(uapi_text)
            else:
                out_lines.append(line)

        dst_file.write_text("".join(out_lines), encoding="utf-8")


def main() -> int:
    if len(sys.argv) != 4 or "-h" in sys.argv or "--help" in sys.argv:
        print(
            f"Usage: {sys.argv[0]} <clib_include_dir> <uapi_include_dir> <out_dir>",
            file=sys.stderr,
        )
        return 1

    merge_headers(Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
