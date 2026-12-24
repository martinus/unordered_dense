#!/usr/bin/env python3
"""Ratios of scripts/ab/realloc_vector.sh's output to the std::vector map (#391).

    python3 scripts/ab/realloc_vector_table.py out.txt [more.txt ...]

One line per (workload, kind, malloc setting, base): the vector map's median octave geomean (ns
per entry, or bytes per entry for rss), then every other variant as its median over the vector's
median, below 1.00 is smaller or faster, with the min-max of the per-round ratios. A round pairs
the variants of one pass, which the script interleaves.
"""

import sys, statistics
from collections import defaultdict

# lines: kind alloc variant work base p1..p5 geomean g
data = defaultdict(list)
for path in sys.argv[1:]:
    for line in open(path):
        f = line.split()
        if len(f) != 12 or f[10] != "geomean":
            continue
        kind, alloc, variant, work, base = f[:5]
        data[(kind, alloc, work, int(base), variant)].append(float(f[11]))

keys = sorted({k[:4] for k in data})
print(f"{'work':9} {'kind':4} {'alloc':6} {'base':>9} {'vector':>9} | ratio to vector, median of rounds (min-max over rounds paired by round)")
for kind, alloc, work, base in sorted(keys, key=lambda k: (k[2], k[0], k[1], k[3])):
    vec = data.get((kind, alloc, work, base, "vector"))
    if not vec:
        continue
    cells = []
    for v in ("realloc", "reserved", "segmented", "virtual"):
        xs = data.get((kind, alloc, work, base, v))
        if not xs:
            continue
        rs = [x / y for x, y in zip(xs, vec)]
        cells.append(f"{v} {statistics.median(xs) / statistics.median(vec):.3f} ({min(rs):.3f}-{max(rs):.3f})")
    print(f"{work:9} {kind:4} {alloc:6} {base:>9} {statistics.median(vec):9.3f} | " + "  ".join(cells))
