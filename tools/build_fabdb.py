#!/usr/bin/env python3
"""Convert an as-built database JSON into the tablet's .fabdb files.

Input : the master JSON ({slug: {title, entries: [{title, location, values, notes, category}]}})
Output: <outdir>/<slug>.fabdb for every database, plus <outdir>/index.txt

    python tools/build_fabdb.py path/to/cyanlabs_asbuilt_master.json data/db

Location masks look like "726-12-01: xxxx-****-xxxx": '*' marks the nibbles the
entry describes, the final two characters stand for the line checksum.
Entries the tablet cannot edit safely (unparseable location, split masks, fields
wider than 8 nibbles) are kept out of the output and counted in the report.
"""
import collections
import json
import re
import sys
from pathlib import Path

LOC = re.compile(r"^\s*(?:DE[0-9A-Fa-f]{2}\s*/\s*)?0?([0-9A-Fa-f]{3})-(\d{2})-(\d{2})\s*:?\s*([x*\-\s]+)$")
HEX = re.compile(r"^[0-9A-Fa-f]+$")


# The tablet font covers ASCII plus the degree sign.
TRANSLATE = {"\u00ba": "\u00b0", "\u2019": "'", "\u2018": "'", "\u201c": '"', "\u201d": '"', "\u2013": "-",
             "\u2014": "-", "\u00a0": " ", "\u2026": "...", "\u00d7": "x", "\u2264": "<=", "\u2265": ">=", "\u00bd": "1/2"}


def clean(text):
    text = (text or "").replace("\r", "")
    text = "".join(TRANSLATE.get(c, c) for c in text)
    text = "".join(c if (" " <= c <= "~" or c in "\n\u00b0") else "?" for c in text)
    parts = [p.strip() for p in text.split("\n") if p.strip()]
    return " / ".join(parts).replace("|", "/")


def years(title):
    m = re.search(r"((?:19|20)\d{2})\s*[-–]\s*((?:19|20)?\d{2})(?!\d)", title)
    if m:
        y0, y1 = int(m.group(1)), int(m.group(2))
        if y1 < 100:
            y1 += (y0 // 100) * 100
        return y0, y1
    m = re.search(r"((?:19|20)\d{2})\s*\+", title)
    if m:
        return int(m.group(1)), 2099
    m = re.search(r"\(((?:19|20)\d{2})\)", title)
    if m:
        return int(m.group(1)), int(m.group(1))
    return 0, 0


def convert(db):
    rows, skipped, addrs = [], collections.Counter(), collections.Counter()
    for e in db.get("entries", []):
        m = LOC.match((e.get("location") or "").strip().split("\n")[0])
        if not m:
            skipped["location not understood"] += 1
            continue
        addr, block, line = m.group(1).upper(), int(m.group(2)), int(m.group(3))
        mask = re.sub(r"[\-\s]", "", m.group(4))
        data_nibbles = len(mask) - 2
        sel = [i for i, c in enumerate(mask[:max(data_nibbles, 0)]) if c == "*"]
        if not sel or block == 0 or line == 0 or data_nibbles > 10:
            skipped["no data nibbles marked"] += 1
            continue
        if sel != list(range(sel[0], sel[-1] + 1)):
            skipped["split mask"] += 1
            continue
        start, count = sel[0], len(sel)
        if count > 8:
            skipped["field wider than 8 nibbles"] += 1
            continue
        values, extra = [], []
        for v in (e.get("values") or "").replace("\r", "").split("\n"):
            v = v.strip()
            if not v:
                continue
            key, sep, label = v.partition("=")
            key = key.strip()
            if sep and HEX.match(key) and len(key) == count and label.strip():
                values.append((key.upper(), clean(label)))
            else:
                extra.append(v)
        notes = clean("\n".join(filter(None, [e.get("notes") or ""] + extra)))
        addrs[addr] += 1
        rows.append((addr, block, line, start, count, clean(e.get("category")), clean(e.get("title")) or "(untitled)", values, notes))
    return rows, skipped, addrs


def main():
    src, outdir = Path(sys.argv[1]), Path(sys.argv[2])
    outdir.mkdir(parents=True, exist_ok=True)
    master = json.loads(src.read_text(encoding="utf-8"))
    index, total_in, total_out, all_skipped = [], 0, 0, collections.Counter()
    for slug, db in sorted(master.items()):
        rows, skipped, addrs = convert(db)
        total_in += len(db.get("entries", []))
        all_skipped.update(skipped)
        if not rows:
            continue
        addr = addrs.most_common(1)[0][0]
        rows = [r for r in rows if r[0] == addr]
        total_out += len(rows)
        title = clean(db.get("title")) or slug
        lines = [f"D|{slug}|{title}|{addr}"]
        for (_, block, line, start, count, cat, name, values, notes) in rows:
            lines.append(f"F|{block}|{line}|{start}|{count}|{cat}|{name}")
            lines += [f"V|{k}|{label}" for k, label in values]
            if notes:
                lines.append(f"N|{notes}")
        (outdir / f"{slug}.fabdb").write_text("\n".join(lines) + "\n", encoding="utf-8")
        y0, y1 = years(title)
        index.append(f"{slug}|{title}|{addr}|{len(rows)}|{y0}|{y1}")
    (outdir / "index.txt").write_text("\n".join(index) + "\n", encoding="utf-8")
    print(f"{len(index)} databases, {total_out} of {total_in} entries converted")
    for reason, n in all_skipped.most_common():
        print(f"  left out: {n:5d}  {reason}")


if __name__ == "__main__":
    main()
