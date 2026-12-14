#!/usr/bin/env python3
"""Split Palgrave's The Golden Treasury (Project Gutenberg eBook #19221, plain text) into one
file per poem for the vent corpus (D246), plus an index linking each file to its poem.

Usage: python3 tools/corpus/split_golden_treasury.py SOURCE.txt OUT_DIR

Each poem file holds the title, the author, a blank line, then the poem's lines (indentation
relative to the poem kept). An untitled poem (e.g. a Shakespeare sonnet) takes its first line as
its title. index.csv lists number, book, title, author, file, bytes and the source line range.
Project Gutenberg's header, footer and licence text are not copied (the text itself is public
domain); the anthology is credited in OUT_DIR/README.md.
"""
import csv
import re
import sys
from pathlib import Path

BOOKS = ("FIRST BOOK.", "SECOND BOOK.", "THIRD BOOK.", "FOURTH BOOK.")
END_MARK = "PALGRAVE'S NOTES."
# A poem heading: "     12. TITLE." or "     4." (untitled) or "     93.--II." (a further part of
# the poem before). Headings are numbered in sequence, which tells them apart from date lines
# such as "     1803." under a title.
HEAD = re.compile(r"^ {3,}(\d+)\.(?:\s*(?:--)?\s*(.*\S))?\s*$")
AUTHOR = re.compile(r"^ {3,}(?:--\s*)?([A-Z][A-Z0-9 .,'&()\-]*[A-Z.])\s*$")
ROMAN = re.compile(r"^[IVXL]+\.?$")


def slug(text, limit=60):
    s = re.sub(r"[^A-Za-z0-9]+", "-", text).strip("-").lower()
    return s[:limit].strip("-") or "untitled"


def titlecase(text):
    small = {"a", "an", "and", "as", "at", "but", "by", "for", "from", "in", "of", "on", "or",
             "the", "to", "with", "o'er"}
    words = text.lower().split()
    out = []
    for i, w in enumerate(words):
        out.append(w if (i and w in small) else w[:1].upper() + w[1:])
    return " ".join(out)


def name_case(text):
    # "P. B. SHELLEY" -> "P. B. Shelley"; initials stay capital.
    out = []
    for w in text.split():
        if re.fullmatch(r"([A-Z]\.)+", w):
            out.append(w)
        elif out and w.lower() in ("of", "de", "the", "and"):
            out.append(w.lower())
        else:
            out.append(w[:1] + w[1:].lower())
    return " ".join(out)


def main(src, out_dir):
    lines = Path(src).read_text(encoding="utf-8", errors="replace").replace("\r", "").split("\n")
    # Body: from the first book heading to Palgrave's notes.
    start = next(i for i, l in enumerate(lines) if l.strip() == BOOKS[0])
    end = next(i for i, l in enumerate(lines) if l.strip() == END_MARK)
    book = 0
    poems, cur = [], None
    i = start
    while i < end:
        line = lines[i]
        s = line.strip()
        if s in BOOKS:
            if cur:
                poems.append(cur)
                cur = None
            book = BOOKS.index(s) + 1
            # Skip the book's prose summary: everything up to the next numbered heading.
            i += 1
            while i < end and not HEAD.match(lines[i]) and lines[i].strip() not in BOOKS:
                i += 1
            continue
        m = HEAD.match(line)
        expected = cur["number"] + 1 if cur else (poems[-1]["number"] + 1 if poems else 1)
        if m and int(m.group(1)) != expected:
            m = None  # a date line such as "1803." under a title, not a heading
        if m:
            if cur:
                poems.append(cur)
            title = (m.group(2) or "").strip()
            part = None
            if ROMAN.match(title) and cur:
                # A further part of the poem before (e.g. "93.--II."): name it after that poem.
                part = title.rstrip(".")
                title = cur["base"] + " " + part
            j = i + 1
            # A wrapped title continues on the next non-blank uppercase lines before a blank.
            while title and j < end and lines[j].strip() \
                    and lines[j].strip().upper() == lines[j].strip():
                title += " " + lines[j].strip()
                j += 1
            prev_base = cur["base"] if (cur and part) else None
            cur = {"number": int(m.group(1)), "book": book, "title": title.rstrip(".").rstrip(","),
                   "body": [], "first": i + 1, "part": part}
            cur["base"] = prev_base or cur["title"]
            i = j
            continue
        if cur is not None:
            cur["body"].append(line)
            cur["last"] = i + 1
        i += 1
    if cur:
        poems.append(cur)

    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    rows, problems = [], []
    for p in poems:
        body = p["body"]
        while body and not body[-1].strip():
            body.pop()
        while body and not body[0].strip():
            body.pop(0)
        author = ""
        am = AUTHOR.match(body[-1]) if body else None
        if am:
            body.pop()
            author = am.group(1).strip().rstrip(".")
            while body and not body[-1].strip():
                body.pop()
        if not author:
            problems.append(f"poem {p['number']}: no author line found")
        indent = min((len(l) - len(l.lstrip()) for l in body if l.strip()), default=0)
        text_lines = [l[indent:].rstrip() for l in body]
        # A date line under the title ("1803.") is kept, flush left.
        text_lines = [l.strip() if re.fullmatch(r"\s*\d{4}\.", l) else l for l in text_lines]
        title = p["title"] or next((l.strip() for l in text_lines if l.strip()), "Untitled")
        title = titlecase(title) if p["title"] else title
        if p.get("part"):
            base, roman = title.rsplit(" ", 1)
            title = base + " " + roman.upper()
        author_out = name_case(author) if author else "Anonymous"
        name = f"{p['number']:03d}-{slug(title)}.txt"
        content = f"{title}\n{author_out}\n\n" + "\n".join(text_lines) + "\n"
        (out / name).write_text(content, encoding="utf-8")
        rows.append({"number": p["number"], "book": p["book"], "title": title,
                     "author": author_out, "file": name, "bytes": len(content.encode("utf-8")),
                     "source_lines": f"{p['first']}-{p.get('last', p['first'])}"})
    with open(out / "index.csv", "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    nums = [r["number"] for r in rows]
    missing = sorted(set(range(1, max(nums) + 1)) - set(nums))
    print(f"{len(rows)} poems written to {out} (numbers 1..{max(nums)}; missing: {missing or 'none'})")
    sizes = sorted(r["bytes"] for r in rows)
    print(f"bytes: min {sizes[0]}, median {sizes[len(sizes)//2]}, max {sizes[-1]}, total {sum(sizes)}")
    for msg in problems:
        print("warning:", msg)
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(2)
    sys.exit(main(sys.argv[1], sys.argv[2]))
