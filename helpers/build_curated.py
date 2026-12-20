#!/usr/bin/env python3
"""
Verse O' Clock - curated verse pack builder.

Reads a plain-text list of verse references (content/verses.txt), pulls the KJV
text for each one, and writes the same flat binary files the firmware reads:

  toc.bin      1357 records: (u32 entry_index, u16 count)   one per time slot
  entries.bin  1357 records: (u16 book, u16 chapter, u16 verse,
                              u32 text_off, u16 comp_len, u16 text_len)
  texts.bin    Unishox2-compressed verse texts (each verse stored once)
  daily.bin      the same verses in "one a day" order (Daily verse mode)
  manifest.json  sizes, sha256 and a content "version" the device compares
  content.ver    that same version string, for pre-loaded LittleFS images
  VERSES.md      the collection as readable text, for reviewing

Every one of the 1357 time slots (01:01 .. 23:59) gets exactly one verse:

  1. If a listed verse's chapter:verse equals the clock time, it is shown at
     that minute (Philippians 4:13 at 04:13; John 14:27 at 14:27).
  2. Otherwise, in the afternoon, a 12-hour match is used (Proverbs 3:5 at
     03:05 and, where nothing claims 15:05, a 3:05 verse again at 3:05 PM).
     When several verses share a time, the first gets the morning and the
     second the afternoon. A trailing "*" in the list moves a verse to the
     front of that queue.
  3. Every remaining minute deals from a shuffled deck of the whole list, so
     each verse comes round evenly and never twice in a row.

Usage (from the repo root):
  pip install unishox2-py3
  python helpers/build_curated.py                 # writes content/
  python helpers/build_curated.py --review        # print every verse + checks
"""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import random
import re
import struct
import sys
import urllib.request
from collections import Counter
from pathlib import Path
from typing import Dict, List, Optional, Tuple

REPO_ROOT = Path(__file__).resolve().parent.parent
DATA_BASE = "https://raw.githubusercontent.com/aruljohn/Bible-KJV/master/"

HOURS = 23
MINUTES = 59
SLOT_COUNT = HOURS * MINUTES  # 1357, must match SLOT_COUNT in voc_shared.ino

# Same order as BOOKS[] in common/voc_shared.ino (book_id is 1-based).
BOOKS = [
    "Genesis", "Exodus", "Leviticus", "Numbers", "Deuteronomy",
    "Joshua", "Judges", "Ruth", "1 Samuel", "2 Samuel", "1 Kings", "2 Kings",
    "1 Chronicles", "2 Chronicles", "Ezra", "Nehemiah", "Esther", "Job", "Psalms",
    "Proverbs", "Ecclesiastes", "Song of Solomon", "Isaiah", "Jeremiah", "Lamentations",
    "Ezekiel", "Daniel", "Hosea", "Joel", "Amos", "Obadiah", "Jonah", "Micah", "Nahum",
    "Habakkuk", "Zephaniah", "Haggai", "Zechariah", "Malachi",
    "Matthew", "Mark", "Luke", "John", "Acts", "Romans", "1 Corinthians", "2 Corinthians",
    "Galatians", "Ephesians", "Philippians", "Colossians", "1 Thessalonians", "2 Thessalonians",
    "1 Timothy", "2 Timothy", "Titus", "Philemon", "Hebrews", "James", "1 Peter", "2 Peter",
    "1 John", "2 John", "3 John", "Jude", "Revelation",
]
BOOK_ALIASES = {
    "psalm": "Psalms",
    "songofsongs": "Song of Solomon",
    "song": "Song of Solomon",
    "revelations": "Revelation",
}

# ---------------------------------------------------------------------------
# Display fit check
# ---------------------------------------------------------------------------
# The home screen prints the verse in FreeSans12pt7b, wrapped to 74% of the
# 800 px panel. It allows 6 lines, but the 6th runs into the status bar, so the
# pack keeps every verse to 5. These are that font's (width, xAdvance, xOffset)
# for ASCII 0x20..0x7E, copied from Adafruit GFX, so the wrap below is the same
# arithmetic the firmware does.
FONT_12PT = [
    (0,6,0), (2,8,3), (6,8,1), (13,13,0), (11,13,1), (20,21,1), (14,16,1), (2,5,1), (5,8,2),
    (5,8,1), (7,9,1), (10,14,2), (2,7,2), (6,8,1), (2,6,2), (7,7,0), (11,13,1), (5,13,3), (11,13,1),
    (11,13,1), (11,13,1), (11,13,1), (11,13,1), (11,13,1), (11,13,1), (11,13,1), (2,6,2), (2,6,2),
    (12,14,1), (12,14,1), (12,14,1), (10,13,2), (22,24,1), (16,16,0), (13,16,2), (15,17,1),
    (14,17,2), (12,15,2), (11,14,2), (16,18,1), (13,17,2), (2,7,2), (9,13,1), (14,16,2), (10,14,2),
    (16,20,2), (13,18,2), (17,19,1), (12,16,2), (17,19,1), (14,17,2), (14,16,1), (12,15,1),
    (13,17,2), (15,15,0), (22,22,0), (15,16,0), (16,16,0), (13,15,1), (4,7,2), (7,7,0), (4,7,1),
    (9,11,1), (15,13,-1), (5,6,1), (12,13,1), (12,13,1), (10,12,1), (11,13,1), (11,13,1), (5,7,1),
    (11,13,1), (10,13,1), (2,5,2), (4,6,0), (11,12,1), (2,5,1), (17,19,1), (10,13,1), (11,13,1),
    (12,13,1), (11,13,1), (6,8,1), (10,12,1), (5,7,1), (10,13,1), (12,12,0), (17,17,0), (11,11,0),
    (11,11,0), (10,12,1), (5,8,1), (2,6,2), (5,8,2), (10,12,1),
]
PANEL_W = 800
VERSE_BLOCK_W = int(PANEL_W * 0.74)  # blockMaxW in renderHomeScreen()
MAX_LINES = 5


def text_width(s: str) -> int:
    """Pixel width as Adafruit_GFX::getTextBounds() reports it."""
    x = 0
    minx: Optional[int] = None
    maxx: Optional[int] = None
    for ch in s:
        w, adv, xo = FONT_12PT[ord(ch) - 0x20]
        x1 = x + xo
        x2 = x1 + w - 1
        minx = x1 if minx is None else min(minx, x1)
        maxx = x2 if maxx is None else max(maxx, x2)
        x += adv
    if minx is None or maxx is None or maxx < minx:
        return 0
    return maxx - minx + 1


def wrap_lines(s: str, max_width: int = VERSE_BLOCK_W) -> List[str]:
    """Port of wrapLines() in renderHomeScreen(), without the line limit."""
    s = s.strip()
    lines: List[str] = []
    start = 0
    n = len(s)
    while start < n:
        while start < n and s[start] == " ":
            start += 1
        if start >= n:
            break
        end = start
        last_space = -1
        while end < n:
            if s[end] == " ":
                last_space = end
            if text_width(s[start:end + 1]) > max_width:
                break
            end += 1
        if end >= n:
            cut = n
        elif last_space > start:
            cut = last_space
        else:
            cut = end
        line = s[start:cut].strip()
        if not line:
            break
        lines.append(line)
        start = cut + 1 if cut < n and s[cut] == " " else cut
    return lines


# ---------------------------------------------------------------------------
# Daily verse mode: fit check
# ---------------------------------------------------------------------------
# In Daily verse mode the screen holds the date and one verse, set as large as
# will fit: FreeSerif 24pt, else 18pt, else 12pt. These are the fonts' xAdvance
# values for ASCII 0x20..0x7E (from Adafruit GFX) and the same limits as
# DAILY_FITS / dailyTextWidth() in common/voc_daily.ino. Keep the two in step.
SERIF_ADV = {
    24: [
    12, 16, 19, 23, 24, 39, 37, 9, 16, 16, 24, 27, 12, 16, 12, 14, 23, 24, 23, 23, 24, 24, 23, 24,
    23, 24, 12, 12, 27, 27, 27, 21, 41, 34, 30, 31, 34, 29, 27, 35, 34, 15, 18, 33, 29, 41, 34, 34,
    27, 34, 31, 25, 28, 34, 33, 45, 34, 33, 29, 16, 14, 16, 22, 23, 12, 20, 24, 21, 23, 21, 18, 22,
    23, 13, 16, 24, 12, 37, 23, 23, 24, 23, 16, 17, 13, 23, 22, 32, 23, 22, 20, 23, 9, 23, 23,
    ],
    18: [
    9, 12, 14, 17, 17, 29, 27, 7, 12, 12, 18, 20, 9, 12, 9, 10, 18, 18, 17, 17, 18, 17, 18, 18,
    18, 17, 9, 9, 20, 20, 20, 16, 30, 25, 22, 23, 25, 21, 20, 25, 25, 11, 13, 25, 21, 31, 25, 25,
    20, 25, 23, 19, 21, 25, 25, 33, 25, 25, 21, 12, 10, 12, 16, 17, 9, 15, 17, 16, 17, 16, 13, 16,
    17, 10, 12, 18, 9, 27, 17, 17, 17, 17, 12, 13, 10, 17, 16, 24, 17, 16, 15, 17, 7, 17, 17,
    ],
    12: [
    6, 8, 10, 12, 12, 20, 19, 5, 8, 8, 12, 14, 6, 8, 6, 7, 12, 12, 12, 12, 12, 12, 12, 12,
    12, 12, 6, 6, 14, 14, 14, 11, 21, 17, 15, 16, 17, 15, 14, 17, 17, 8, 9, 17, 15, 21, 17, 17,
    14, 17, 16, 13, 15, 17, 17, 23, 17, 17, 15, 8, 7, 8, 11, 12, 6, 10, 12, 11, 12, 11, 9, 11,
    12, 7, 8, 12, 6, 19, 12, 12, 12, 12, 8, 9, 7, 12, 11, 16, 12, 11, 10, 12, 5, 12, 12,
    ],
}
DAILY_TEXT_W = 704                       # DAILY_TEXT_W in voc_daily.ino
DAILY_FITS = [(24, 5), (18, 7), (12, 9)]  # (point size, most lines)


def daily_wrap(s: str, size: int) -> List[str]:
    """Port of dailyWrap() in voc_daily.ino: greedy word wrap on advance widths."""
    adv = SERIF_ADV[size]
    space = adv[0]
    lines: List[str] = []
    cur = ""
    cur_w = 0
    for word in s.split():
        w = sum(adv[ord(ch) - 0x20] for ch in word)
        if cur and cur_w + space + w > DAILY_TEXT_W:
            lines.append(cur)
            cur, cur_w = word, w
        elif cur:
            cur, cur_w = cur + " " + word, cur_w + space + w
        else:
            cur, cur_w = word, w
    if cur:
        lines.append(cur)
    return lines


def daily_fit(s: str) -> Optional[Tuple[int, int]]:
    """(point size, lines) the daily screen will use, or None if nothing fits."""
    for size, most in DAILY_FITS:
        n = len(daily_wrap(s, size))
        if n <= most:
            return size, n
    return None


# ---------------------------------------------------------------------------
# Verse list + KJV text
# ---------------------------------------------------------------------------
class Verse:
    __slots__ = ("book_id", "chapter", "verse", "section", "starred", "text")

    def __init__(self, book_id: int, chapter: int, verse: int, section: str, starred: bool = False):
        self.book_id = book_id
        self.chapter = chapter
        self.verse = verse
        self.section = section
        self.starred = starred  # first claim on its matching clock time
        self.text = ""

    @property
    def key(self) -> Tuple[int, int, int]:
        return (self.book_id, self.chapter, self.verse)

    @property
    def ref(self) -> str:
        return f"{BOOKS[self.book_id - 1]} {self.chapter}:{self.verse}"


def _norm(s: str) -> str:
    return re.sub(r"[^a-z0-9]+", "", s.lower())


_BOOK_LOOKUP = {_norm(b): i for i, b in enumerate(BOOKS, start=1)}
for _alias, _name in BOOK_ALIASES.items():
    _BOOK_LOOKUP[_alias] = BOOKS.index(_name) + 1

LINE_RE = re.compile(r"^(.+?)\s+(\d+)\s*:\s*(\d+)\s*(\*?)$")


def parse_list(path: Path) -> Tuple[List[Verse], List[str]]:
    """Returns (verses in file order, without repeats; list of problems)."""
    verses: List[Verse] = []
    problems: List[str] = []
    seen = set()
    section = "Verses"
    for lineno, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1):
        line = raw.strip()
        if not line:
            continue
        if line.startswith("##"):
            section = line.lstrip("#").strip() or section
            continue
        if line.startswith("#"):
            continue
        m = LINE_RE.match(line)
        if not m:
            problems.append(f"line {lineno}: can't read {line!r} (expected 'Book 1:2' or 'Book 1:2 *')")
            continue
        book_id = _BOOK_LOOKUP.get(_norm(m.group(1)))
        if not book_id:
            problems.append(f"line {lineno}: unknown book {m.group(1)!r}")
            continue
        v = Verse(book_id, int(m.group(2)), int(m.group(3)), section, starred=bool(m.group(4)))
        if v.key in seen:
            continue  # listed under two sections; keep the first
        seen.add(v.key)
        verses.append(v)
    return verses, problems


def load_book(book: str, kjv_dir: Path) -> Dict[Tuple[int, int], str]:
    """{(chapter, verse): text} for one book, downloading it once if needed."""
    fn = re.sub(r"\s+", "", book) + ".json"
    path = kjv_dir / fn
    if not path.exists():
        kjv_dir.mkdir(parents=True, exist_ok=True)
        req = urllib.request.Request(DATA_BASE + fn, headers={"User-Agent": "VerseOClockBuilder/4"})
        with urllib.request.urlopen(req, timeout=30) as resp:
            path.write_bytes(resp.read())
    data = json.loads(path.read_text(encoding="utf-8"))
    out: Dict[Tuple[int, int], str] = {}
    for chapter in data["chapters"]:
        ch = int(chapter["chapter"])
        for v in chapter["verses"]:
            out[(ch, int(v["verse"]))] = v["text"]
    return out


def clean_text(t: str) -> str:
    # The display font is 7-bit ASCII; anything else is silently dropped on
    # screen, so typographic apostrophes/quotes become their plain forms.
    t = t.replace("\u2019", "'").replace("\u2018", "'")
    t = t.replace("\u201c", '"').replace("\u201d", '"').replace("\u2014", "-")
    return re.sub(r"\s+", " ", t).strip()


def attach_texts(verses: List[Verse], kjv_dir: Path) -> List[str]:
    problems: List[str] = []
    cache: Dict[int, Dict[Tuple[int, int], str]] = {}
    for v in verses:
        if v.book_id not in cache:
            cache[v.book_id] = load_book(BOOKS[v.book_id - 1], kjv_dir)
        raw = cache[v.book_id].get((v.chapter, v.verse))
        if raw is None:
            problems.append(f"{v.ref}: no such verse")
            continue
        v.text = clean_text(raw)
        bad = sorted({c for c in v.text if not (0x20 <= ord(c) <= 0x7E)})
        if bad:
            problems.append(f"{v.ref}: characters the display can't draw: {bad}")
        letters = [c for c in v.text if c.isalpha()]
        if letters and sum(c.isupper() for c in letters) > len(letters) // 2:
            problems.append(f"{v.ref}: the source text is in capitals")
        n = len(wrap_lines(v.text))
        if n > MAX_LINES:
            problems.append(f"{v.ref}: {n} lines on screen (limit {MAX_LINES}) - too long to show whole")
        if not bad and daily_fit(v.text) is None:
            problems.append(f"{v.ref}: does not fit the Daily verse screen even in the smallest type")
    return problems


# ---------------------------------------------------------------------------
# Slot assignment
# ---------------------------------------------------------------------------
def slot_index(hour: int, minute: int) -> int:
    return (hour - 1) * MINUTES + (minute - 1)


def assign_slots(verses: List[Verse]) -> Tuple[List[int], int, int]:
    """Returns (verse index per slot, exact 24h matches, 12h matches)."""
    n = len(verses)
    # Verses that could claim each chapter:verse time, starred ones first,
    # then in list order.
    by_cv: Dict[Tuple[int, int], List[int]] = {}
    for i, v in enumerate(verses):
        by_cv.setdefault((v.chapter, v.verse), []).append(i)
    for queue in by_cv.values():
        queue.sort(key=lambda i: (not verses[i].starred, i))

    slots: List[Optional[int]] = [None] * SLOT_COUNT
    exact = twelve = 0
    for h in range(1, HOURS + 1):
        for m in range(1, MINUTES + 1):
            si = slot_index(h, m)
            if (h, m) in by_cv:
                slots[si] = by_cv[(h, m)][0]
                exact += 1
            elif h > 12 and (h - 12, m) in by_cv:
                queue = by_cv[(h - 12, m)]
                slots[si] = queue[1] if len(queue) > 1 else queue[0]
                twelve += 1

    # Deal the rest from a shuffled deck, reshuffling each time it runs out.
    # A card that would repeat its neighbour goes back in the deck for later.
    rng = random.Random("verse-o-clock-comfort-and-hope")
    deck: List[int] = []
    for si in range(SLOT_COUNT):
        if slots[si] is not None:
            continue
        prev_v = slots[si - 1] if si > 0 else None
        next_v = slots[si + 1] if si + 1 < SLOT_COUNT else None
        pick = None
        for _ in range(4 * n + 8):
            if not deck:
                deck = list(range(n))
                rng.shuffle(deck)
            cand = deck.pop()
            if n > 2 and cand in (prev_v, next_v):
                deck.insert(0, cand)
                continue
            pick = cand
            break
        if pick is None:
            pick = deck.pop() if deck else 0
        slots[si] = pick

    return [s for s in slots if s is not None], exact, twelve


# ---------------------------------------------------------------------------
# Daily verse order
# ---------------------------------------------------------------------------
# Daily verse mode shows one verse per calendar day: day N after the start date
# shows entry N of daily.bin, and the list starts over when it runs out.
#
# content/daily_start.txt gives the start date and the verses that open the
# cycle, in order. Everything else follows with the sections mixed evenly, so
# a week never sits in one theme. The order within a section comes from a hash
# of each reference, which keeps the calendar mostly unchanged when a verse is
# added or removed.
DAILY_MAGIC = b"VOCD"
DAILY_FORMAT = 1
DAILY_SEED = "verse-o-clock-daily"
START_RE = re.compile(r"^#\s*start\s*:\s*(\d{4})-(\d{2})-(\d{2})\s*$", re.IGNORECASE)


def parse_daily_start(path: Path, verses: List[Verse]) -> Tuple[Optional[dt.date], List[int], List[str]]:
    """Returns (start date, indexes of the opening verses in order, problems)."""
    problems: List[str] = []
    start: Optional[dt.date] = None
    first: List[int] = []
    if not path.exists():
        return None, [], [f"{path}: missing (it holds the Daily verse start date)"]
    index = {v.key: i for i, v in enumerate(verses)}
    seen = set()
    for lineno, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1):
        line = raw.strip()
        if not line:
            continue
        m = START_RE.match(line)
        if m:
            try:
                start = dt.date(int(m.group(1)), int(m.group(2)), int(m.group(3)))
            except ValueError:
                problems.append(f"{path.name} line {lineno}: not a real date")
            continue
        if line.startswith("#"):
            continue
        m = LINE_RE.match(line)
        book_id = _BOOK_LOOKUP.get(_norm(m.group(1))) if m else None
        if not m or not book_id:
            problems.append(f"{path.name} line {lineno}: can't read {line!r}")
            continue
        key = (book_id, int(m.group(2)), int(m.group(3)))
        if key not in index:
            problems.append(f"{path.name} line {lineno}: {line} is not in verses.txt")
        elif key not in seen:
            seen.add(key)
            first.append(index[key])
    if start is None:
        problems.append(f"{path.name}: needs a line like '# start: 2026-12-20'")
    return start, first, problems


def daily_order(verses: List[Verse], first: List[int]) -> List[int]:
    """Every verse index exactly once, in the order the days will show them."""
    taken = set(first)
    by_section: Dict[str, List[int]] = {}
    for i, v in enumerate(verses):
        if i not in taken:
            by_section.setdefault(v.section, []).append(i)

    keyed: List[Tuple[float, str, int]] = []
    for section, idxs in by_section.items():
        idxs.sort(key=lambda i: hashlib.sha256((DAILY_SEED + "|" + verses[i].ref).encode()).hexdigest())
        phase = int(hashlib.sha256((DAILY_SEED + "|" + section).encode()).hexdigest()[:8], 16) / 2**32
        for k, i in enumerate(idxs):
            # spread each section evenly over the whole cycle
            keyed.append(((k + phase) / len(idxs), section, i))
    keyed.sort()
    rest = [i for _, _, i in keyed]

    # Two days running from the same chapter read like a repeat: move the
    # second one a little later.
    def chapter(i: int) -> Tuple[int, int]:
        return (verses[i].book_id, verses[i].chapter)

    order = list(first)
    pending = rest
    while pending:
        pick = 0
        if order:
            for j, cand in enumerate(pending[:12]):
                if chapter(cand) != chapter(order[-1]):
                    pick = j
                    break
        order.append(pending.pop(pick))
    return order


# ---------------------------------------------------------------------------
# Output
# ---------------------------------------------------------------------------
def sha256_bytes(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def build(verses: List[Verse], out_dir: Path, start: dt.date, first: List[int]) -> None:
    try:
        import unishox2  # pip install unishox2-py3
    except Exception:
        raise SystemExit("ERROR: Python module 'unishox2' not found. Install with: pip install unishox2-py3")

    slots, exact, twelve = assign_slots(verses)
    assert len(slots) == SLOT_COUNT

    # Each verse's text is stored once; many slots point at it.
    texts = bytearray()
    where: List[Tuple[int, int, int]] = []  # (offset, comp_len, text_len)
    for v in verses:
        comp, orig_len = unishox2.compress(v.text)
        if unishox2.decompress(comp, orig_len) != v.text:
            raise SystemExit(f"ERROR: {v.ref} does not survive compression round-trip")
        utf8_len = len(v.text.encode("utf-8"))
        where.append((len(texts), len(comp), utf8_len + 1))  # +1: room for the C terminator
        texts.extend(comp)

    toc = bytearray()
    entries = bytearray()
    for si, vi in enumerate(slots):
        v = verses[vi]
        off, clen, tlen = where[vi]
        toc += struct.pack("<IH", si, 1)
        entries += struct.pack("<HHHIHH", v.book_id, v.chapter, v.verse, off, clen, tlen)

    # daily.bin: 12-byte header, then one 14-byte record per day, in the same
    # layout as entries.bin and pointing into the same texts.bin.
    order = daily_order(verses, first)
    assert sorted(order) == list(range(len(verses)))
    anchor_day = (start - dt.date(1970, 1, 1)).days
    daily = bytearray(DAILY_MAGIC + struct.pack("<HHI", DAILY_FORMAT, len(order), anchor_day))
    for vi in order:
        v = verses[vi]
        off, clen, tlen = where[vi]
        daily += struct.pack("<HHHIHH", v.book_id, v.chapter, v.verse, off, clen, tlen)

    files = {"toc.bin": bytes(toc), "entries.bin": bytes(entries), "texts.bin": bytes(texts),
             "daily.bin": bytes(daily)}
    version = sha256_bytes("".join(sha256_bytes(files[k]) for k in sorted(files)).encode())[:12]
    manifest = {
        "pack": "comfort-and-hope",
        "version": version,
        "verses": len(verses),
        "daily_start": start.isoformat(),
        "files": {k: {"size": len(b), "sha256": sha256_bytes(b)} for k, b in files.items()},
    }

    out_dir.mkdir(parents=True, exist_ok=True)
    for name, blob in files.items():
        (out_dir / name).write_bytes(blob)
    (out_dir / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    (out_dir / "content.ver").write_text(version, encoding="utf-8")

    # Readable copy of the collection
    md = ["# Comfort & Hope collection", "",
          f"{len(verses)} verses, King James Version. Generated from `verses.txt` by "
          "`helpers/build_curated.py`; edit that list, not this file.", ""]
    section = None
    for v in verses:
        if v.section != section:
            section = v.section
            md += [f"## {section}", ""]
        md += [f"**{v.ref}**  ", v.text, ""]
    (out_dir / "VERSES.md").write_text("\n".join(md), encoding="utf-8")

    # The calendar for Daily verse mode: one full pass through the list.
    last = start + dt.timedelta(days=len(order) - 1)
    cal = ["# Daily verse calendar", "",
           f"In Daily verse mode the clock shows one verse a day, in this order. The list has "
           f"{len(order)} verses, so this pass runs from {start:%B} {start.day}, {start.year} to "
           f"{last:%B} {last.day}, {last.year} and then starts again from the top. Generated by "
           "`helpers/build_curated.py` from `verses.txt` and `daily_start.txt`; edit those, not this file.", "",
           "| Date | Verse |", "| --- | --- |"]
    for n, vi in enumerate(order):
        d = start + dt.timedelta(days=n)
        cal.append(f"| {d:%a} {d:%b} {d.day}, {d.year} | {verses[vi].ref} |")
    (out_dir / "DAILY.md").write_text("\n".join(cal) + "\n", encoding="utf-8")

    shown = Counter(slots)
    print(f"verses:        {len(verses)}")
    print(f"time slots:    {SLOT_COUNT}  ({exact} match the clock exactly, {twelve} match on a 12-hour clock)")
    print(f"times shown:   each verse {min(shown.values())}-{max(shown.values())}x per day")
    print(f"toc.bin:       {len(toc)} bytes")
    print(f"entries.bin:   {len(entries)} bytes")
    print(f"texts.bin:     {len(texts)} bytes")
    sizes = Counter(daily_fit(v.text)[0] for v in verses)
    print(f"daily.bin:     {len(daily)} bytes  (starts {start.isoformat()}; type size "
          + ", ".join(f"{pt}pt x{sizes[pt]}" for pt, _ in DAILY_FITS) + ")")
    print(f"version:       {version}")
    print(f"written to:    {out_dir}")


def review(verses: List[Verse]) -> None:
    section = None
    for v in verses:
        if v.section != section:
            section = v.section
            print(f"\n## {section}")
        n = len(wrap_lines(v.text)) if v.text else 0
        print(f"{v.ref} [{n}] {v.text}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", type=Path, default=REPO_ROOT / "content" / "verses.txt")
    ap.add_argument("--out", type=Path, default=REPO_ROOT / "content")
    ap.add_argument("--daily-start", type=Path, default=REPO_ROOT / "content" / "daily_start.txt",
                    help="start date and opening verses for Daily verse mode")
    ap.add_argument("--kjv-dir", type=Path, default=REPO_ROOT / ".kjv-cache",
                    help="where downloaded KJV book files are kept")
    ap.add_argument("--review", action="store_true", help="print every verse with its on-screen line count")
    args = ap.parse_args()

    verses, problems = parse_list(args.list)
    if not verses and not problems:
        problems.append(f"{args.list}: no verses listed")
    problems += attach_texts(verses, args.kjv_dir)
    start, first, daily_problems = parse_daily_start(args.daily_start, verses)
    problems += daily_problems

    if args.review:
        review(verses)

    if problems:
        print("\nProblems:", file=sys.stderr)
        for p in problems:
            print("  - " + p, file=sys.stderr)
        return 0 if args.review else 1

    if not args.review:
        assert start is not None
        build(verses, args.out, start, first)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
