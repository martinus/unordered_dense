#!/usr/bin/env python3
"""Every block in scripts/mutate/bugs/*.txt still applies to the file it mutates.

mutate.py refuses a whole bug file when one block's `old` text no longer matches exactly once, and
nothing runs mutate.py on a normal change. So an edit to a header silently switches off every
mutant of that file until someone next runs it: #400 changed `d.fd` to `d.fd()` in mapped_view.h
and disabled all of mapped-view.txt, found one PR later (#402), and a rename once disabled 46
blocks of invariants.txt. This runs the tool's own check, `bug_mutants`, without building anything.

The target is the `--file` named in the bug file's header comment, as its usage line gives it, and
unordered_dense.h when there is none (mutate.py's default).
"""

import importlib.util
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent.parent
CORE = REPO / "scripts" / "mutate" / "mutate_core.py"
BUGS = REPO / "scripts" / "mutate" / "bugs"
DEFAULT_TARGET = "include/ankerl/unordered_dense.h"


def main():
    spec = importlib.util.spec_from_file_location("mutate_core", CORE)
    core = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(core)

    failed = 0
    for bug_file in sorted(BUGS.glob("*.txt")):
        text = bug_file.read_text(encoding="utf-8")
        named = re.search(r"--file\s+(\S+)", text)
        target = REPO / (named.group(1) if named else DEFAULT_TARGET)
        rel = bug_file.relative_to(REPO)
        if not target.exists():
            print("%s: its target %s does not exist" % (rel, target.relative_to(REPO)))
            failed += 1
            continue
        try:
            core.bug_mutants(core.parse_bug_file(str(bug_file)), target.read_text(encoding="utf-8"))
        except RuntimeError as e:
            print("%s against %s: %s" % (rel, target.relative_to(REPO), e))
            print("  Update the block's `old` text to the code as it is now (and its `new` text to"
                  " the same bug), or mutate.py refuses the whole file.")
            failed += 1
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
