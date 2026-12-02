#!/usr/bin/env python3
import argparse
import os
from pathlib import Path
import shutil
from subprocess import run
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]

# Every public header, the opt-in ones included: a header outside the filter is never checked, so its
# NOLINT comments are never checked either, and clang-format moving a long trailing NOLINT onto the
# next line went unnoticed in all three opt-in headers.
HEADER_FILTER = r"(^|.*/)include/ankerl/[^/]*\.h$"


def main():
    p = argparse.ArgumentParser(
        description="Run clang-tidy on every header in include/ankerl, through one file that includes them all"
    )
    p.add_argument("--std", default="c++17", help="C++ standard (default: c++17)")
    p.add_argument(
        "--binary",
        default=os.environ.get("UNORDERED_DENSE_CLANG_TIDY", "clang-tidy"),
        help=(
            "clang-tidy to run, also settable via UNORDERED_DENSE_CLANG_TIDY. CI pins a "
            "version here: .clang-tidy enables whole families, families gain checks in every "
            "release, so an unpinned clang-tidy turns a toolchain bump into a red build."
        ),
    )
    args = p.parse_args()

    if not (clang_tidy := shutil.which(args.binary)):
        print(f"Error: {args.binary} not found in PATH", file=sys.stderr)
        raise SystemExit(1)

    headers = sorted((ROOT / "include" / "ankerl").glob("*.h"))
    with tempfile.TemporaryDirectory() as tmp:
        tu = Path(tmp) / "all_headers.cpp"
        tu.write_text("".join(f"#include <ankerl/{h.name}> // NOLINT(misc-include-cleaner)\n" for h in headers))
        # Exit with clang-tidy's exit code. The file is outside the repository, so the config is named.
        ec = run(
            [
                clang_tidy,
                str(tu),
                f"--config-file={ROOT / '.clang-tidy'}",
                f"--header-filter={HEADER_FILTER}",
                "--warnings-as-errors=*",
                "--",
                f"-std={args.std}",
                "-I",
                str(ROOT / "include"),
            ]
        ).returncode
    raise SystemExit(ec)


if __name__ == "__main__":
    main()
