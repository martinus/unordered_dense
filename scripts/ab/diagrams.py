#!/usr/bin/env python3
"""The byte-level index-layout figures for the hash map index post.

One script rather than twelve hand-written SVGs, because the point of the set is that they are
comparable: one byte is one cell of the same width in every figure, the same fill means the same
kind of information everywhere (teal a fingerprint, sky a distance or displacement, amber an index
into a value array, violet an overflow counter, grey a key or value that is actually there), and a
figure that is drawn rather than generated drifts from that within an hour.

Metadata rows are drawn one cell per *slot* and aligned across rows, so that slot i of the
fingerprints sits above slot i of the indices and two maps' metadata can be compared column by
column; the real byte count of each row is in its caption. That is the only place the drawing is
not to scale, and it is the one that makes the figures readable.

Stdlib only, no dependency, and the output renders in a README or a GitHub-flavoured page.

    scripts/ab/diagrams.py [--surface] [outdir]\n\n--surface gives every figure its own background, switched with the reader's colour\nscheme. Use it for a figure that goes in a README, not for one that goes on the blog.
"""
import os
import sys

BYTE = 26          # one byte, one cell, in every figure
ROW = 30           # cell height
LEFT = 132         # where the diagram starts, so the row labels have room
W = 760

STYLE = """
    .mono{font-family:ui-monospace,Menlo,Consolas,monospace;font-size:11px}
    .muted{fill:#6b7280}
    .lbl{fill:#1f2937;font-size:12px}
    .hd{fill:#1f2937;font-weight:600}
    .cell{fill:#fff;stroke:#1f2937;stroke-width:1.2}
    .fp{fill:#ccfbf1}
    .dist{fill:#e0f2fe}
    .idx{fill:#fef3c7}
    .ovf{fill:#ede9fe}
    .payload{fill:#f1f5f9}
    .sent{fill:url(#hatch);stroke:#9ca3af;stroke-width:1.2}
    .arrow{stroke:#0f766e;stroke-width:1.6;fill:none;marker-end:url(#head)}
    .thin{stroke:#9ca3af;stroke-width:1;fill:none}
    .cell.hl{stroke:#0f766e;stroke-width:2.6}
    .box{fill:#f6f8fa;stroke:#9ca3af;stroke-width:1.2}
"""

DEFS = """
    <pattern id="hatch" width="6" height="6" patternUnits="userSpaceOnUse" patternTransform="rotate(45)">
      <line x1="0" y1="0" x2="0" y2="6" stroke="#d1d5db" stroke-width="2"/>
    </pattern>
    <marker id="head" markerWidth="8" markerHeight="8" refX="6" refY="4" orient="auto">
      <path d="M0,0 L8,4 L0,8 z" fill="#0f766e"/>
    </marker>
"""


def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


# Whether a figure carries its own background and switches it with the reader's colour scheme.
#
# Off by default, which is what the blog wants: that page's background is hard-coded #FFFFFF, and an
# SVG in an `<img>` follows the *reader's* scheme rather than the page's, so a switching figure turns
# dark on a white page for a dark-mode reader. On for a figure that goes in a README, where GitHub
# darkens the page underneath and a transparent figure puts #1f2937 ink on #0d1117 at 1.2:1. The
# rule is one or the other and never a scheme block without a surface to go with it -- that shipped
# once and gave a dark-mode reader the title at 1.05:1 on white.
SURFACE = False


def svg(height, body, width=W):
    extra = ""
    rect = ""
    if SURFACE:
        extra = ('    .surface{fill:#ffffff}\n'
                 '    @media (prefers-color-scheme: dark){\n'
                 '      .surface{fill:#0d1117}\n'
                 '      .muted{fill:#9ca3af}.lbl{fill:#e6edf3}.hd{fill:#f0f6fc}\n'
                 '      .cell{stroke:#8b949e}.thin{stroke:#6e7681}.box{fill:#161b22;stroke:#6e7681}\n'
                 '    }\n')
        rect = f'  <rect class="surface" width="{width}" height="{height}"/>\n'
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height}" '
            f'font-family="Inter, system-ui, sans-serif" font-size="13">\n'
            f'  <style>{STYLE}{extra}  </style>\n  <defs>{DEFS}  </defs>\n{rect}{body}</svg>\n')


def text(x, y, s, cls="lbl", anchor="start", weight=None):
    w = f' font-weight="{weight}"' if weight else ""
    return (f'  <text x="{x:.0f}" y="{y:.0f}" class="{cls}" text-anchor="{anchor}"{w}>'
            f'{esc(s)}</text>\n')


def row(x, y, cells, h=ROW, unit=BYTE):
    """cells: list of (label, css class, width in units). Text centred, small text if it is long."""
    out = ""
    cx = x
    for label, cls, span in cells:
        w = span * unit
        out += f'  <rect x="{cx:.0f}" y="{y:.0f}" width="{w:.0f}" height="{h}" class="cell {cls}"/>\n'
        if label:
            size = 11 if len(label) * 6.6 < w else (9 if len(label) * 5.6 < w else 8)
            out += (f'  <text x="{cx + w / 2:.0f}" y="{y + h / 2 + 4:.0f}" class="mono" '
                    f'text-anchor="middle" font-size="{size}">{esc(label)}</text>\n')
        cx += w
    return out


def brace(x0, x1, y, label, up=False):
    """A flat span marker under (or over) a run of cells, with a label."""
    d = -6 if up else 6
    ty = y + (-10 if up else 18)
    return (f'  <path d="M{x0:.0f},{y:.0f} L{x0:.0f},{y + d:.0f} L{x1:.0f},{y + d:.0f} '
            f'L{x1:.0f},{y:.0f}" class="thin"/>\n'
            + text((x0 + x1) / 2, ty, label, "muted", "middle"))


def note(y, s, x=20):
    return text(x, y, s, "muted")


# --------------------------------------------------------------------------- the figures

def hashmap_basics():
    """What an open addressing lookup does, and where the five questions sit in it."""
    b = text(20, 24, "one lookup in an open addressing hash map", "hd")

    def mark(x, y, n):
        return (f'  <circle cx="{x}" cy="{y}" r="9" fill="#0f766e"/>\n'
                f'  <text x="{x}" y="{y + 4}" text-anchor="middle" fill="#ffffff" font-size="11" '
                f'font-weight="600">{n}</text>\n')

    # the key, the hash, and which bits of it go where
    y = 46
    b += row(20, y, [("key", "payload", 3)])
    b += f'  <path d="M{20 + 3 * BYTE + 4},{y + ROW / 2} L{20 + 3 * BYTE + 26},{y + ROW / 2}" class="arrow"/>\n'
    b += row(20 + 3 * BYTE + 30, y, [("hash", "dist", 3)])
    hx = 20 + 6 * BYTE + 60
    b += f'  <path d="M{hx - 26},{y + ROW / 2} L{hx - 4},{y + ROW / 2}" class="arrow"/>\n'
    b += row(hx, y, [("home bits", "dist", 4), ("", "", 5), ("fp", "fp", 2)])
    b += text(hx, y - 8, "the 64 bit hash", "muted")
    b += text(hx + 11 * BYTE + 8, y + 20, "kept beside the slot", "muted")

    # the metadata, with the home slot the top bits picked
    y = 150
    b += text(20, y - 22, "the metadata", "hd")
    b += text(112, y - 22, "a byte or two per slot", "muted")
    cells = [("--", "", 1), ("A2", "fp", 1), ("--", "", 1), ("7C", "fp", 1), ("11", "fp", 1),
             ("--", "", 1), ("A2", "fp", 1), ("3F", "fp", 1), ("--", "", 1), ("62", "fp", 1),
             ("A2", "fp", 1), ("--", "", 1), ("18", "fp", 1), ("--", "", 1), ("5E", "fp", 1),
             ("--", "", 1)]
    b += row(LEFT, y, cells)
    b += text(LEFT - 12, y + 20, "metadata", "muted", "end")
    home = LEFT + 6 * BYTE
    b += (f'  <rect x="{home}" y="{y - 3}" width="{BYTE}" height="{ROW + 6}" fill="none" '
          f'stroke="#0f766e" stroke-width="2"/>\n')
    # the top bits pick that slot
    b += (f'  <path d="M{hx + 2 * BYTE},{46 + ROW + 2} C{hx + 2 * BYTE},{y - 40} '
          f'{home + BYTE / 2},{y - 40} {home + BYTE / 2},{y - 8}" class="arrow"/>\n')
    b += mark(hx + 2 * BYTE + 22, 46 + ROW + 30, 1)
    b += text(hx + 2 * BYTE + 36, 46 + ROW + 34, "home: which slot the key belongs in", "muted")
    b += mark(LEFT + BYTE / 2, y + ROW + 24, 2)
    b += text(LEFT + BYTE / 2 + 14, y + ROW + 28,
              "here? one compare says whether any of these sixteen could be mine", "muted")
    b += mark(LEFT + 16 * BYTE + 22, y + ROW / 2, 4)
    b += (f'  <path d="M{LEFT + 16 * BYTE + 34},{y + ROW / 2} L{LEFT + 16 * BYTE + 56},{y + ROW / 2}" '
          f'class="arrow"/>\n')
    b += text(LEFT + 16 * BYTE + 60, y + 14, "where next:", "muted")
    b += text(LEFT + 16 * BYTE + 60, y + 28, "on to the next", "muted")
    b += mark(LEFT + BYTE / 2, y + ROW + 46, 3)
    b += text(LEFT + BYTE / 2 + 14, y + ROW + 50, "absent: an empty slot proves the key is not in the table", "muted")

    # the slots
    y = 264
    b += row(LEFT, y, [("", "" if i in (0, 2, 5, 8, 11, 13, 15) else "payload", 1) for i in range(16)])
    b += text(LEFT - 12, y + 20, "slots", "muted", "end")
    b += brace(LEFT, LEFT + 16 * BYTE, y + ROW, "the key and the value, or an index that finds them")
    b += mark(LEFT + BYTE / 2, y + ROW + 46, 5)
    b += text(LEFT + BYTE / 2 + 14, y + ROW + 50, "gone: what does erasing one of them leave behind?", "muted")

    return svg(y + 158, b)


def byte_ruler(x, y, segments, width=None):
    """The block drawn to true byte scale, with a tick per byte and the offsets labelled.

    This goes at the *top* of a layout figure, because it is the anatomy: how many bytes there are
    and how they are divided. The detail rows below expand one of these segments at a time, in the
    same colour and under the same name, and they are drawn one cell per *slot* so that two maps can
    be compared column by column -- which is why they are not to scale and this is.
    """
    total = sum(n for _, _, n in segments)
    width = width or 600
    scale = width / total
    h = 16
    out = ""
    cx = x
    for label, cls, n in segments:
        w = n * scale
        out += f'  <rect x="{cx:.1f}" y="{y}" width="{w:.1f}" height="{h}" class="cell {cls}"/>\n'
        if w > len(label) * 6.6:
            out += (f'  <text x="{cx + w / 2:.1f}" y="{y + h - 4}" class="mono" text-anchor="middle" '
                    f'font-size="9">{esc(label)}</text>\n')
        cx += w
    # one faint tick per byte, so the count is countable rather than asserted
    for i in range(total + 1):
        tx = x + i * scale
        out += (f'  <line x1="{tx:.1f}" y1="{y + h}" x2="{tx:.1f}" y2="{y + h + (5 if i % 8 else 8)}" '
                f'stroke="#9ca3af" stroke-width="{0.6 if i % 8 else 1}"/>\n')
    off = 0
    for label, _, n in segments + [("", "", 0)]:
        tx = x + off * scale
        anchor = "start" if off == 0 else ("end" if off == total else "middle")
        out += (f'  <text x="{tx:.1f}" y="{y + h + 21}" class="muted" text-anchor="{anchor}" '
                f'font-size="10">{off}</text>\n')
        off += n
    # no total label: every figure's title already says how many bytes it is
    return out


def anatomy(title, segments, y=40):
    """A figure's opening: what it is, then the bytes it is made of, to scale."""
    b = text(20, 24, title, "hd")
    b += byte_ruler(LEFT, y, segments)
    return b


ANATOMY_H = 96  # where the first detail row goes, under the byte strip


def rh_bucket():
    """unordered_dense 4.11.0: distance above fingerprint in one word."""
    b = anatomy("one bucket: 8 bytes, and no key in it",
                [("distance", "dist", 3), ("fp", "fp", 1), ("value index", "idx", 4)])
    y = ANATOMY_H + 20
    b += text(20, y - 12, "a run of buckets, and what an insert does to it", "hd")
    b += row(LEFT, y, [(t, "", 2) for t in ["1.9C>3", "2.5B>0", "3.11>5", "1.E0>1", "2.A7>4", "0"]])
    b += text(LEFT - 12, y + 20, "before", "muted", "end")
    y2 = y + 56
    b += row(LEFT, y2, [("1.9C>3", "", 2), ("2.5B>0", "", 2), ("2.33>6", "fp", 2), ("4.11>5", "", 2),
                        ("2.E0>1", "", 2), ("3.A7>4", "", 2)])
    b += text(LEFT - 12, y2 + 20, "after", "muted", "end")
    b += f'  <path d="M{LEFT + 5 * BYTE},{y + ROW + 4} L{LEFT + 5 * BYTE},{y2 - 4}" class="arrow"/>\n'
    b += text(LEFT + 12 * BYTE + 14, y + 20, "each cell reads", "muted")
    b += text(LEFT + 12 * BYTE + 14, y + 36, "distance . fp > value index", "muted")
    return svg(y2 + ROW + 24, b)


def swiss_group():
    """abseil: one control byte per slot, sixteen compared at once."""
    b = anatomy("abseil: 16 control bytes for 16 slots", [("ctrl[]", "fp", 16)])
    y = ANATOMY_H + 22
    b += text(20, y - 12, "the hash, split in two", "hd")
    b += row(LEFT, y, [("H2", "fp", 1), ("", "", 5), ("H1", "dist", 2)])
    b += text(LEFT - 12, y + 20, "64 bit hash", "muted", "end")
    b += text(LEFT + 8 * BYTE + 14, y + 13, "H2: the top 7 bits, stored as the control byte", "muted")
    b += text(LEFT + 8 * BYTE + 14, y + 29, "H1: the whole hash, masked, picks the group", "muted")

    y += 76
    tags = [("80", "", 1), ("2C", "fp", 1), ("80", "", 1), ("7A", "fp", 1),
            ("FE", "ovf", 1), ("2C", "fp", 1), ("11", "fp", 1), ("80", "", 1),
            ("4D", "fp", 1), ("80", "", 1), ("2C", "fp", 1), ("FE", "ovf", 1),
            ("63", "fp", 1), ("80", "", 1), ("09", "fp", 1), ("5E", "fp", 1)]
    b += row(LEFT, y, tags)
    b += text(LEFT - 12, y + 20, "ctrl[]", "muted", "end")
    b += brace(LEFT, LEFT + 16 * BYTE, y + ROW,
               "one 16 byte load, one compare, one movemask: sixteen verdicts")

    y += 84
    b += row(LEFT, y, [("", "payload", 1)] * 16)
    b += text(LEFT - 12, y + 20, "slots[]", "muted", "end")
    b += brace(LEFT, LEFT + 16 * BYTE, y + ROW, "the key and the value, in the slot")
    return svg(y + ROW + 40, b)


def boost_group15():
    """boost: fifteen slots and an overflow byte."""
    b = anatomy("boost: 16 metadata bytes for 15 slots",
                [("h00 .. h14", "fp", 15), ("ofw", "ovf", 1)])
    y = ANATOMY_H + 22
    tags = [("h00", "fp", 1), ("h01", "fp", 1), ("h02", "fp", 1), ("--", "", 1), ("h04", "fp", 1),
            ("h05", "fp", 1), ("--", "", 1), ("h07", "fp", 1), ("h08", "fp", 1), ("h09", "fp", 1),
            ("h10", "fp", 1), ("--", "", 1), ("h12", "fp", 1), ("h13", "fp", 1), ("h14", "fp", 1),
            ("ofw", "ovf", 1)]
    b += row(LEFT, y, tags)
    b += text(LEFT - 12, y + 20, "group15", "muted", "end")
    b += brace(LEFT, LEFT + 15 * BYTE, y + ROW, "0 available, otherwise 2..255 of the hash")

    y += 84
    b += text(20, y - 12, "the overflow byte: one bit per hash class", "hd")
    b += row(LEFT, y, [(str(i), "ovf" if i == 3 else "", 1) for i in range(8)])
    b += text(LEFT - 12, y + 20, "ofw", "muted", "end")
    b += text(LEFT + 8 * BYTE + 14, y + 13, "an insert that found this group full set bit 3,", "muted")
    b += text(LEFT + 8 * BYTE + 14, y + 29, "because its hash is 3 mod 8, and probed on", "muted")

    y += 76
    b += row(LEFT, y, [("", "payload", 1)] * 15)
    b += text(LEFT - 12, y + 20, "slots[]", "muted", "end")
    b += brace(LEFT, LEFT + 15 * BYTE, y + ROW, "the key and the value, in the slot")
    return svg(y + ROW + 40, b)


def f14_chunk():
    """folly F14: fourteen tags and two counters."""
    b = anatomy("folly F14: 16 metadata bytes for 14 slots",
                [("tags_", "fp", 14), ("ctl", "ovf", 1), ("out", "ovf", 1)])
    y = ANATOMY_H + 22
    tags = [(t, "fp", 1) for t in ["3A", "--", "91", "3A", "07", "--", "C4", "5F", "--", "22",
                                   "3A", "8B", "--", "6E"]]
    b += row(LEFT, y, tags + [("ctl", "ovf", 1), ("out", "ovf", 1)])
    b += text(LEFT - 12, y + 20, "F14Chunk", "muted", "end")
    b += brace(LEFT, LEFT + 14 * BYTE, y + ROW, "tags_: 0 is empty, otherwise the top byte of the hash")

    y += 84
    b += row(LEFT, y, [("scale", "dist", 2), ("hosted", "ovf", 2)], unit=BYTE * 2)
    b += text(LEFT - 12, y + 20, "ctl", "muted", "end")
    b += text(LEFT + 8 * BYTE + 14, y + 13, "four bits of capacity scale, in chunk 0 only, and four", "muted")
    b += text(LEFT + 8 * BYTE + 14, y + 29, "bits counting the keys hosted here that belong elsewhere", "muted")

    y += 54
    b += row(LEFT, y, [("saturating count", "ovf", 8)])
    b += text(LEFT - 12, y + 20, "out", "muted", "end")
    b += text(LEFT + 8 * BYTE + 14, y + 13, "how many keys wanted this chunk and did not fit,", "muted")
    b += text(LEFT + 8 * BYTE + 14, y + 29, "including those that had already passed a full one", "muted")

    y += 60
    b += row(LEFT, y, [("", "payload", 1)] * 14)
    b += text(LEFT - 12, y + 20, "items", "muted", "end")
    b += brace(LEFT, LEFT + 14 * BYTE, y + ROW, "the key and the value, in the chunk")
    return svg(y + ROW + 40, b)


def emhash8_index():
    """emhash8: a chain through the index, and a fingerprint in the spare bits."""
    b = anatomy("emhash8: 8 index bytes per bucket, and no key",
                [("next", "dist", 4), ("slot", "idx", 4)])
    y = ANATOMY_H + 22
    b += text(20, y - 12, "the slot word, when the table has fewer than 2^32 slots", "hd")
    b += row(LEFT, y, [("hash bits", "fp", 5), ("slot", "idx", 3)])
    b += text(LEFT - 12, y + 20, "slot", "muted", "end")
    b += brace(LEFT, LEFT + 5 * BYTE, y + ROW, "everything above log2(bucket count)")
    b += text(LEFT + 8 * BYTE + 14, y + 13, "a fingerprint that costs nothing, because", "muted")
    b += text(LEFT + 8 * BYTE + 14, y + 29, "the word has to be loaded anyway", "muted")

    y += 90
    b += text(20, y - 12, "the chain, threaded through the index", "hd")
    b += row(LEFT, y, [("next 2", "dist", 2), ("--", "", 2), ("next 4", "dist", 2), ("--", "", 2),
                       ("end", "dist", 2), ("--", "", 2)])
    b += text(LEFT - 12, y + 20, "index[]", "muted", "end")
    b += (f'  <path d="M{LEFT + 1 * BYTE},{y + ROW} C{LEFT + 1 * BYTE},{y + ROW + 26} '
          f'{LEFT + 5 * BYTE},{y + ROW + 26} {LEFT + 5 * BYTE},{y + ROW + 2}" class="arrow"/>\n')
    b += (f'  <path d="M{LEFT + 5 * BYTE},{y + ROW} C{LEFT + 5 * BYTE},{y + ROW + 40} '
          f'{LEFT + 9 * BYTE},{y + ROW + 40} {LEFT + 9 * BYTE},{y + ROW + 2}" class="arrow"/>\n')
    y += 96
    b += row(LEFT, y, [(str(i), "payload", 2) for i in range(6)])
    b += text(LEFT - 12, y + 20, "values", "muted", "end")
    b += brace(LEFT, LEFT + 12 * BYTE, y + ROW, "a dense vector, in insertion order")
    return svg(y + ROW + 40, b)


def emilib_state():
    """emilib: a state byte per slot, homes rounded to a group."""
    b = anatomy("emilib: 16 state bytes for 16 slots", [("states[]", "fp", 16)])
    y = ANATOMY_H + 22
    st = [("80", "", 1), ("A2", "fp", 1), ("80", "", 1), ("del", "ovf", 1),
          ("11", "fp", 1), ("A2", "fp", 1), ("80", "", 1), ("7C", "fp", 1),
          ("80", "", 1), ("3F", "fp", 1), ("del", "ovf", 1), ("80", "", 1),
          ("62", "fp", 1), ("80", "", 1), ("A2", "fp", 1), ("18", "fp", 1)]
    b += row(LEFT, y, st)
    b += text(LEFT - 12, y + 20, "states[]", "muted", "end")
    b += brace(LEFT, LEFT + 16 * BYTE, y + ROW,
               "empty is -128, deleted its own value, otherwise the hash mod 253")

    y += 84
    b += row(LEFT, y, [("", "payload", 1)] * 16)
    b += text(LEFT - 12, y + 20, "slots[]", "muted", "end")
    b += brace(LEFT, LEFT + 16 * BYTE, y + ROW, "the key and the value, in the slot")
    return svg(y + ROW + 40, b)


def indivi_metagroup():
    """indivi: fragments, counters an erase can undo, and distance nibbles."""
    b = anatomy("indivi flat_umap: 32 metadata bytes for 16 slots",
                [("hfrags", "fp", 16), ("oflws", "ovf", 8), ("dists", "dist", 8)])
    y = ANATOMY_H + 22
    b += row(LEFT, y, [(t, "fp", 1) for t in ["9C", "--", "41", "9C", "07", "--", "B3", "5A",
                                              "--", "22", "9C", "8E", "--", "6D", "F1", "--"]])
    b += text(LEFT - 12, y + 20, "hfrags", "muted", "end")
    b += brace(LEFT, LEFT + 16 * BYTE, y + ROW, "one byte per slot, compared with one SIMD instruction")

    y += 84
    b += row(LEFT, y, [(str(v), "ovf", 2) for v in [0, 1, 0, 0, 2, 0, 0, 0]])
    b += text(LEFT - 12, y + 20, "oflws", "muted", "end")
    b += brace(LEFT, LEFT + 16 * BYTE, y + ROW,
               "8 counters, one per hash class, drawn across the sixteen slots they cover")

    y += 84
    b += row(LEFT, y, [(str(v), "dist", 1) for v in [0, 1, 0, 0, 2, 0, 1, 0, 0, 0, 3, 0, 1, 0, 0, 0]])
    b += text(LEFT - 12, y + 20, "dists", "muted", "end")
    b += brace(LEFT, LEFT + 16 * BYTE, y + ROW,
               "a four bit distance from home per slot, two to a byte")
    return svg(y + ROW + 44, b)


def group_block():
    """unordered_dense 5.0: the 88 byte block."""
    b = anatomy("unordered_dense 5.0: an 88 byte block for 16 slots, in one allocation",
                [("fingerprints", "fp", 16), ("overflow", "ovf", 8), ("value index", "idx", 64)])
    y = ANATOMY_H + 22
    b += row(LEFT, y, [(t, "fp", 1) for t in ["9C", "--", "41", "9C", "07", "--", "B3", "5A",
                                              "--", "22", "9C", "8E", "--", "6D", "F1", "--"]])
    b += text(LEFT - 12, y + 20, "fingerprints", "muted", "end")
    b += brace(LEFT, LEFT + 16 * BYTE, y + ROW, "one byte per slot: 0 is empty, otherwise the low byte of the hash")

    y += 84
    b += row(LEFT, y, [(str(v), "ovf", 2) for v in [0, 1, 0, 0, 2, 0, 0, 0]])
    b += text(LEFT - 12, y + 20, "overflow", "muted", "end")
    b += brace(LEFT, LEFT + 16 * BYTE, y + ROW,
               "8 counters, one per fingerprint class, drawn across the sixteen slots they cover")

    y += 84
    b += row(LEFT, y, [(str(v), "idx", 1) for v in [7, 0, 3, 12, 5, 0, 1, 9, 0, 4, 2, 8, 0, 6, 11, 0]])
    b += text(LEFT - 12, y + 20, "value index", "muted", "end")
    b += brace(LEFT, LEFT + 16 * BYTE, y + ROW, "a uint32_t per slot, four bytes each")

    y += 108
    b += row(LEFT, y, [(str(i), "payload", 2) for i in range(8)])
    b += text(LEFT - 12, y + 20, "m_values", "muted", "end")
    b += brace(LEFT, LEFT + 16 * BYTE, y + ROW, "a std::vector<std::pair<Key, T>> in insertion order")
    for src, dst in ((0, 7), (2, 3), (9, 4)):
        x0 = LEFT + src * BYTE + BYTE / 2
        x1 = LEFT + dst * 2 * BYTE + BYTE
        b += f'  <path d="M{x0},{y - 46} C{x0},{y - 22} {x1},{y - 22} {x1},{y - 2}" class="arrow"/>\n'
    return svg(y + ROW + 44, b)


def index_structure():
    """unordered_dense 5.x for doc/design.md: one lookup through the hash, the index and one block.

    Wider than the post's figures, because the steps of the lookup are written next to the rows
    they happen in. The block's three parts are drawn inside one box, opened up from the index,
    and the values sit in a second box: two allocations, and the arrow from one to the other is
    the only connection. The data is one consistent example: twelve slots in use, one of them the
    fingerprint being looked up, and value indices that point into a vector longer than shown.
    """
    w = 940
    cw = 34                          # one slot, one byte cell
    x0, x1 = LEFT, LEFT + 16 * cw    # the diagram's column
    bx0, bx1 = 16, x1 + 14           # the boxes, row labels included
    nx = bx1 + 18                    # where the notes start
    fps = ["9C", "", "41", "E3", "07", "", "B3", "5A", "", "22", "C6", "8E", "", "6D", "F1", ""]
    idx = [17, None, 3, 41, 8, None, 26, 4, None, 12, 33, 0, None, 21, 9, None]
    cnt = [0, 1, 0, 0, 0, 2, 0, 0]
    hit = 7

    def label(y, s):
        return text(x0 - 12, y + 20, s, "muted", "end")

    def notes(y, lines, cls="lbl"):
        return "".join(text(nx, y + 14 + 16 * i, ln, cls) for i, ln in enumerate(lines))

    def small(x, y, s, anchor="middle"):
        return text(x, y, s, "muted", anchor).replace('class="muted"', 'class="muted" font-size="10"')

    def box(y0, y1, title, title_y=None):
        return (f'  <rect x="{bx0}" y="{y0}" width="{bx1 - bx0}" height="{y1 - y0}" rx="8" class="box"/>\n'
                + text(bx0 + 12, title_y or y0 + 19, title, "hd"))

    def cells(y, values, cls, h=ROW):
        out = ""
        for i, v in enumerate(values):
            empty = v is None or v == ""
            c = "sent" if empty else cls
            if i == hit and values is not cnt:
                c += " hl"
            out += f'  <rect x="{x0 + i * cw}" y="{y}" width="{cw}" height="{h}" class="cell {c}"/>\n'
            if not empty:
                out += (f'  <text x="{x0 + i * cw + cw / 2:.0f}" y="{y + h / 2 + 4:.0f}" class="mono" '
                        f'text-anchor="middle">{esc(str(v))}</text>\n')
        return out

    def heads(y, n, fmt=str):
        return "".join(small(x0 + i * cw + cw / 2, y, fmt(i)) for i in range(n))

    b = text(20, 24, "unordered_dense: the index, one block of it, and one lookup", "hd")

    # the hash: top bits pick the group, the low byte is the fingerprint
    y = 58
    top_w, low_w = 5 * cw, 2 * cw
    b += label(y - 4, "hash(key)")
    b += f'  <rect x="{x0}" y="{y}" width="{top_w}" height="22" class="cell payload"/>\n'
    b += f'  <rect x="{x0 + top_w}" y="{y}" width="{16 * cw - top_w - low_w}" height="22" class="cell"/>\n'
    b += f'  <rect x="{x1 - low_w}" y="{y}" width="{low_w}" height="22" class="cell fp"/>\n'
    b += text(x0 + top_w / 2, y + 15, "top bits: group 3", "mono", "middle")
    b += text(x1 - low_w / 2, y + 15, "5A", "mono", "middle")
    b += brace(x0, x1, y - 2, "the whole hash: 64 bits", up=True)
    b += notes(y - 4, ["1. The top bits pick the group,", "the low byte is the fingerprint."])

    # the index: one array of blocks
    yi = 120
    bw = 16 * cw / 10
    b += label(yi, "index")
    for i, s in enumerate(["0", "1", "2", "3", "4", "5", "6", "7", "...", "n-1"]):
        if s == "...":
            b += text(x0 + i * bw + bw / 2, yi + 19, s, "lbl", "middle")
            continue
        c = "fp hl" if i == 3 else "payload"
        b += f'  <rect x="{x0 + i * bw:.1f}" y="{yi}" width="{bw:.1f}" height="{ROW}" class="cell {c}"/>\n'
        b += text(x0 + i * bw + bw / 2, yi + 19, s, "mono", "middle")
    b += (f'  <path d="M{x0 + top_w / 2},{y + 22} C{x0 + top_w / 2},{y + 40} {x0 + 3.5 * bw:.0f},{yi - 22} '
          f'{x0 + 3.5 * bw:.0f},{yi - 3}" class="arrow"/>\n')
    b += notes(yi, ["One array of 88 byte blocks,", "one block per group of 16 slots."], "muted")

    # block 3, opened up from the index: everything about its sixteen slots, in one box
    yb = 190
    b += (f'  <path d="M{x0 + 3 * bw:.1f},{yi + ROW} L{bx0 + 8},{yb}" class="thin"/>\n'
          f'  <path d="M{x0 + 4 * bw:.1f},{yi + ROW} L{bx1 - 8},{yb}" class="thin"/>\n')
    yr = yb + 56
    yf = yr + 80
    yc = yf + 70
    yv = yc + 70
    ybe = yv + ROW + 18
    b += box(yb, ybe, "block 3: one 88 byte block, all of it about the same 16 slots")
    scale = 16 * cw / 88
    for name, off, n in (("16 fingerprints", 0, 16), ("8 counters", 16, 8), ("16 value indices", 24, 64)):
        b += small(x0 + (off + n / 2) * scale, yr - 4, name)
    b += byte_ruler(x0, yr, [("", "fp", 16), ("", "ovf", 8), ("", "idx", 64)], width=16 * cw)
    b += label(yr - 6, "in bytes")
    b += notes(yr - 4, ["The block, to scale."], "muted")

    b += heads(yf - 6, 16, lambda i: f"{i}")
    b += label(yf, "fingerprints")
    b += cells(yf, fps, "fp")
    b += notes(yf - 6, ["2. 5A is compared with all 16", "fingerprints in one instruction.",
                        "Slot 7 matches. Hatched is empty."])

    b += heads(yc - 6, 8, lambda i: f"&7={i}")
    b += label(yc, "counters")
    b += cells(yc, cnt, "ovf")
    b += notes(yc - 6, ["On a miss, counter 5A & 7 = 2", "decides: 0 means the key is not",
                        "there, else try the next group."], "muted")

    b += heads(yv - 6, 16, lambda i: f"{i}")
    b += label(yv, "value indices")
    b += cells(yv, idx, "idx")
    b += notes(yv - 6, ["3. Slot 7 says the element is", "values[4]. A uint32_t per slot."])

    # the values: a separate allocation, reached only through a value index
    # (its title goes under the row, so the arrow comes in without crossing it)
    yvb = ybe + 44
    ya = yvb + 16
    yve = ya + ROW + 34
    b += box(yvb, yve, "values: a separate std::vector<std::pair<Key, T>>, in insertion order",
             title_y=yve - 11)
    b += label(ya, "values")
    for i, s in enumerate([str(i) for i in range(15)] + ["..."]):
        if s == "...":
            b += text(x0 + i * cw + cw / 2, ya + 19, s, "lbl", "middle")
            continue
        c = "payload hl" if i == 4 else "payload"
        b += f'  <rect x="{x0 + i * cw}" y="{ya}" width="{cw}" height="{ROW}" class="cell {c}"/>\n'
        b += text(x0 + i * cw + cw / 2, ya + 19, s, "mono", "middle")
    sx, dx = x0 + hit * cw + cw / 2, x0 + 4 * cw + cw / 2
    b += (f'  <path d="M{sx},{yv + ROW} C{sx},{yv + ROW + 40} {dx},{ya - 50} {dx},{ya - 3}" '
          f'class="arrow"/>\n')
    b += notes(ya - 6, ["4. Compare the key in values[4].", "Equal means found."])
    return svg(yve + 20, b, width=w)

def verstable_word():
    """Verstable: a chain in sixteen bits."""
    b = text(20, 24, "Verstable: two metadata bytes per bucket, used as sixteen bits", "hd")
    y = 44
    # to scale: one cell is one bit
    u = 30
    b += row(LEFT, y, [("fragment", "fp", 4), ("home", "ovf", 1), ("displacement", "dist", 11)], unit=u)
    b += text(LEFT - 12, y + 20, "uint16_t", "muted", "end")
    b += text(LEFT + 16 * u + 10, y + 20, "16 bits", "muted")
    for i, (lab, n) in enumerate((("4 bits", 0), ("1", 4), ("11 bits", 5))):
        b += text(LEFT + n * u, y + ROW + 18, lab, "muted")

    y = 150
    b += text(20, y - 12, "the chain: a lookup visits only buckets holding keys that belong to it", "hd")
    bu = BYTE
    b += row(LEFT, y, [("", "", 1), ("home", "fp", 1), ("", "", 1), ("", "", 1), ("+5", "fp", 1),
                       ("", "", 1), ("", "", 1), ("", "", 1), ("end", "fp", 1), ("", "", 1)], unit=bu)
    b += text(LEFT - 12, y + 20, "buckets", "muted", "end")
    b += (f'  <path d="M{LEFT + 1.5 * bu},{y + ROW} C{LEFT + 1.5 * bu},{y + ROW + 26} '
          f'{LEFT + 4.5 * bu},{y + ROW + 26} {LEFT + 4.5 * bu},{y + ROW + 2}" class="arrow"/>\n')
    b += (f'  <path d="M{LEFT + 4.5 * bu},{y + ROW} C{LEFT + 4.5 * bu},{y + ROW + 42} '
          f'{LEFT + 8.5 * bu},{y + ROW + 42} {LEFT + 8.5 * bu},{y + ROW + 2}" class="arrow"/>\n')
    return svg(y + ROW + 66, b)


def ihtab_group():
    """ihtab: eight slots, half load, and a dense element array."""
    b = anatomy("ihtab: a 40 byte group for 8 slots",
                [("tags", "fp", 8), ("indices", "idx", 32)])
    y = ANATOMY_H + 22
    b += row(LEFT, y, [(t, "fp", 1) for t in ["c0", "5A", "80", "11", "c0", "7F", "3C", "c0"]])
    b += text(LEFT - 12, y + 20, "tags", "muted", "end")
    b += brace(LEFT, LEFT + 8 * BYTE, y + ROW, "0xc0 empty, 0x80 deleted, otherwise the top 7 bits")
    b += text(LEFT + 8 * BYTE + 14, y + 13, "both markers have the top two bits set, so one", "muted")
    b += text(LEFT + 8 * BYTE + 14, y + 29, "and-shift-movemask finds every empty slot", "muted")

    y += 84
    b += row(LEFT, y, [(str(v), "idx", 1) for v in [0, 3, 0, 7, 0, 1, 5, 0]])
    b += text(LEFT - 12, y + 20, "indices", "muted", "end")
    b += brace(LEFT, LEFT + 8 * BYTE, y + ROW, "a uint32_t per slot, four bytes each")

    y += 84
    b += row(LEFT, y, [(str(i), "payload" if i not in (2, 4) else "sent", 1) for i in range(8)])
    b += text(LEFT - 12, y + 20, "els", "muted", "end")
    b += brace(LEFT, LEFT + 8 * BYTE, y + ROW, "appended in order, never compacted: the hatched two are erased")
    return svg(y + ROW + 44, b)


def families():
    """flat, dense, node: what a lookup has to touch."""
    col = [20, 268, 516]
    wide = 224
    titles = ["flat", "dense", "node"]
    subs = [["SwissTable, boost,", "F14, indivi, emilib"],
            ["unordered_dense,", "emhash8, F14Vector, ihtab"],
            ["std::unordered_map,", "the node maps"]]
    b = text(20, 24, "three ways to hold the keys, and what one lookup touches", "hd")
    for x, t, ss in zip(col, titles, subs):
        b += text(x, 54, t, "hd")
        for i, line in enumerate(ss):
            b += text(x, 72 + i * 15, line, "muted")

    def column(x, rows):
        out = ""
        yy = 104
        for label, cls, h in rows:
            out += f'  <rect x="{x}" y="{yy}" width="{wide}" height="{h}" class="cell {cls}"/>\n'
            out += text(x + wide / 2, yy + h / 2 + 4, label, "mono", "middle")
            yy += h + 14
        return out, yy

    c0, e0 = column(col[0], [("metadata bytes", "fp", 30), ("key and value here", "payload", 44)])
    c1, e1 = column(col[1], [("metadata bytes", "fp", 30), ("index into the values", "idx", 30),
                             ("key and value, in a vector", "payload", 44)])
    c2, e2 = column(col[2], [("metadata bytes", "fp", 30), ("pointer to a node", "idx", 30),
                             ("key and value, on the heap", "payload", 44)])
    b += c0 + c1 + c2
    ymax = max(e0, e1, e2)
    for x, s2 in ((col[0], "2 loads, 1 region"), (col[1], "3 loads, 2 regions"),
                  (col[2], "3 loads, a node each")):
        b += text(x + wide / 2, ymax + 6, s2, "muted", "middle")
    y = ymax + 34
    return svg(y + 78, b)


def lookup_touches():
    """One hit, per design: the chain of loads, and which of them land in a line already fetched."""
    # kind "same" = the load lands inside the block the metadata came from, so it is usually already
    # in cache. That is true of exactly two designs here, and it is what a merged block buys. It is
    # *not* true of a flat map's key: the control bytes and the slots are different regions of the
    # allocation, and at any real size they are different lines.
    fams = [
        ("keys in the slots", [
            ("abseil, boost, emilib, indivi, F14Value",
             [("metadata", "new"), ("the key", "new")], ""),
            ("Verstable", [("16 bit word", "new"), ("the key", "new")], "+1 per chain step"),
        ]),
        ("keys in a vector", [
            ("unordered_dense 5.0",
             [("16 fingerprints", "new"), ("index", "same"), ("value", "new")], ""),
            ("ihtab", [("8 tags", "new"), ("index", "same"), ("element", "new")], ""),
            ("F14Vector", [("14 tags", "new"), ("index", "new"), ("value", "new")], ""),
            ("unordered_dense 4.11.0", [("bucket word", "new"), ("value", "new")], ""),
            ("emhash8", [("index word", "new"), ("value", "new")], "+1 per chain step"),
        ]),
        ("keys behind a pointer", [
            ("boost, abseil, F14 node",
             [("metadata", "new"), ("the pointer", "new"), ("node", "new")], ""),
            ("std::unordered_map", [("bucket pointer", "new"), ("node", "new")], "+1 per chain step"),
        ]),
    ]
    WW, x0, hw, bw, gap = 880, 236, 50, 124, 12
    b = text(20, 22, "one hit: what it has to wait for, in order", "hd")
    b += text(20, 40, "the hash is arithmetic; every box after it is a load whose address the box "
                      "before it produced, so none of them can start early.", "muted")
    b += text(20, 56, "the amber one is the exception: it lands in a block already fetched, which is "
                      "what a merged block buys.", "muted")
    y = 76
    lx = 20
    b += f'  <rect x="{lx}" y="{y}" width="30" height="18" class="cell dist"/>\n'
    b += text(lx + 38, y + 13, "arithmetic, not a load", "muted")
    lx += 190
    b += f'  <rect x="{lx}" y="{y}" width="30" height="18" class="cell fp"/>\n'
    b += text(lx + 38, y + 13, "a load that goes to memory", "muted")
    lx += 220
    b += f'  <rect x="{lx}" y="{y}" width="30" height="18" class="cell idx"/>\n'
    b += text(lx + 38, y + 13, "a load inside the metadata's own block", "muted")
    y += 40

    for fam, rows in fams:
        b += text(20, y + 12, fam, "hd")
        y += 22
        for name, chain, note in rows:
            b += text(x0 - 12, y + 20, name, "lbl", "end")
            b += f'  <rect x="{x0}" y="{y}" width="{hw}" height="{ROW}" class="cell dist"/>\n'
            b += text(x0 + hw / 2, y + 20, "hash", "mono", "middle")
            x = x0 + hw
            for txt, kind in chain:
                b += f'  <path d="M{x},{y + ROW / 2} L{x + gap - 1},{y + ROW / 2}" class="arrow"/>\n'
                x += gap
                b += (f'  <rect x="{x}" y="{y}" width="{bw}" height="{ROW}" '
                      f'class="cell {"idx" if kind == "same" else "fp"}"/>\n')
                # style= rather than font-size=: `.mono` is a CSS rule and beats a presentation
                # attribute, so the attribute form silently does nothing.
                b += (f'  <text x="{x + bw / 2}" y="{y + 20}" class="mono" text-anchor="middle" '
                      f'style="font-size:{10 if len(txt) * 6.3 < bw else 8}px">{esc(txt)}</text>\n')
                x += bw
            if note:
                b += text(x + 10, y + 20, note, "muted")
            y += ROW + 10
        y += 14
    b += text(20, y + 4, "A flat map waits for two loads and a dense one for three -- unless its "
                         "metadata word already carries the index, which is what", "muted")
    b += text(20, y + 19, "unordered_dense 4.11.0 and emhash8 do, and what they pay for elsewhere.",
              "muted")
    return svg(y + 40, b, width=WW)


def wmap_window():
    """indivi flat_wmap: one byte per slot, and the window read unaligned at the home slot."""
    n, home = 21, 5
    frag = ["4E", "--", "B7", "4E", "--", "9C", "22", "--", "F1", "6D", "--",
            "8E", "9C", "--", "07", "5A", "B3", "--", "41", "--", "C4"]
    b = anatomy("indivi flat_wmap: 1 metadata byte per slot, and no group at all",
                [("hfrags", "fp", 16)])
    y = ANATOMY_H + 26
    b += row(LEFT, y, [(f, "fp", 1) for f in frag[:n]])
    b += text(LEFT - 12, y + 20, "hfrags", "muted", "end")

    # the home slot, and the window that starts there
    hx = LEFT + home * BYTE
    b += (f'  <path d="M{hx + BYTE / 2:.0f},{y - 34:.0f} L{hx + BYTE / 2:.0f},{y - 6:.0f}" '
          'class="arrow"/>\n')
    b += text(hx + BYTE / 2, y - 42, "home = hash >> shift, a slot", "muted", "middle")
    b += brace(hx, hx + 16 * BYTE, y + ROW,
               "the sixteen bytes it compares, loaded unaligned: home is lane 0")

    # what a grouped map would have read instead
    y2 = y + 74
    b += row(LEFT, y2, [(f, "fp", 1) for f in frag[:n]])
    b += text(LEFT - 12, y2 + 20, "hfrags", "muted", "end")
    b += brace(LEFT, LEFT + 16 * BYTE, y2 + ROW,
               "the aligned group a grouped map reads: home is lane 5, and five lanes sit behind it",
               )
    b += (f'  <rect x="{hx:.0f}" y="{y2 - 3:.0f}" width="{BYTE:.0f}" height="{ROW + 6:.0f}" '
          'fill="none" stroke="#0f766e" stroke-width="2"/>\n')

    # the duplicated tail that makes the unaligned load legal
    y3 = y2 + 84
    b += row(LEFT, y3, [("", "fp", 1)] * 12 + [("", "sent", 1)] * 5)
    b += text(LEFT - 12, y3 + 20, "end of array", "muted", "end")
    b += brace(LEFT + 12 * BYTE, LEFT + 17 * BYTE, y3 + ROW,
               "16 bytes duplicating the first group, so a window at the last slot is still one load")
    return svg(y3 + ROW + 44, b)


FIGURES = {
    "hashmap-basics": hashmap_basics,
    "rh-bucket": rh_bucket,
    "swiss-group": swiss_group,
    "boost-group15": boost_group15,
    "f14-chunk": f14_chunk,
    "emhash8-index": emhash8_index,
    "emilib-state": emilib_state,
    "indivi-metagroup": indivi_metagroup,
    "wmap-window": wmap_window,
    "group-block": group_block,
    "index-structure": index_structure,
    "verstable-word": verstable_word,
    "ihtab-group": ihtab_group,
    "families": families,
    "lookup-touches": lookup_touches,
}


# The post's cover and social card. Every design's metadata for one group, as that design defines a
# group, at one byte per cell and nothing else -- no keys, no value indices -- so the rows are
# comparable and the picture is the title: what each map puts in front of its keys. Dark, because
# the blog paints the title over it in white; the header variant drops the labels and dims the
# fills, since it is read through that type, and the social card keeps them, since it is not.
COVER_GROUND = "#080c14"
COVER_FP, COVER_CNT, COVER_DIST, COVER_OTH = "#0f766e", "#5b21b6", "#1e40af", "#3f4c5f"
COVER_ROWS = [
    ("Verstable", "1 bucket", [(2, COVER_OTH)]),
    ("unordered_dense 4.11.0", "1 slot", [(3, COVER_DIST), (1, COVER_FP)]),
    ("emhash8", "1 bucket", [(7, COVER_OTH), (1, COVER_FP)]),
    ("ihtab", "8 slots", [(8, COVER_FP)]),
    ("abseil flat_hash_map", "16 slots", [(16, COVER_FP)]),
    ("emilib", "16 slots", [(16, COVER_FP)]),
    ("boost unordered_flat_map", "15 slots", [(15, COVER_FP), (1, COVER_CNT)]),
    ("folly F14", "14 slots", [(14, COVER_FP), (2, COVER_CNT)]),
    ("unordered_dense 5.0", "16 slots", [(16, COVER_FP), (8, COVER_CNT)]),
    ("indivi flat_umap", "16 slots", [(16, COVER_FP), (8, COVER_CNT), (8, COVER_OTH)]),
]


def cover(path, w, h, byte, gap, pitch, cellh, label_w, f1, f2, pad, labels=True, alpha=0.72):
    wide = max(sum(n for n, _ in r[2]) for r in COVER_ROWS) * (byte + gap) - gap
    x0 = (w - (label_w + pad + wide)) // 2
    sx = x0 + label_w + pad
    y0 = (h - len(COVER_ROWS) * pitch) // 2 + int(cellh * 0.15)
    s = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}" '
         'font-family="Inter, system-ui, sans-serif">',
         f'<rect width="{w}" height="{h}" fill="{COVER_GROUND}"/>']
    for i, (label, slots, parts) in enumerate(COVER_ROWS):
        y = y0 + i * pitch
        if labels:
            s.append(f'<text x="{sx - pad}" y="{y + cellh * 0.62:.0f}" text-anchor="end" '
                     f'font-size="{f1}" fill="#6d7d92">{label}</text>')
            s.append(f'<text x="{sx - pad}" y="{y + cellh * 1.09:.0f}" text-anchor="end" '
                     f'font-size="{f2}" fill="#3d4d61">{slots}</text>')
        x = sx
        for n, fill in parts:
            for _ in range(n):
                s.append(f'<rect x="{x:.0f}" y="{y}" width="{byte}" height="{cellh}" '
                         f'rx="{max(2, byte // 16)}" fill="{fill}" fill-opacity="{alpha}"/>')
                x += byte + gap
    s.append("</svg>")
    open(path, "w").write("\n".join(s))
    print(path)


def main():
    global SURFACE
    args = [a for a in sys.argv[1:] if a != "--surface"]
    SURFACE = "--surface" in sys.argv[1:]
    outdir = args[0] if args else "doc/hashmap-index"
    os.makedirs(outdir, exist_ok=True)
    for name, fn in FIGURES.items():
        path = os.path.join(outdir, name + ".svg")
        with open(path, "w") as f:
            f.write(fn())
        print(path)
    # The header is read through the title, so no labels and dimmer fills; the social card is not.
    cover(os.path.join(outdir, "cover.svg"), 2400, 780, 44, 3, 66, 44, 0, 0, 0, 0,
          labels=False, alpha=0.5)
    cover(os.path.join(outdir, "share.svg"), 1200, 630, 25, 2, 47, 27, 250, 16, 10, 18)


if __name__ == "__main__":
    main()
