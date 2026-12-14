"""Offline expansion from aligned VOICEVOX and eiyomi readings.

Only comparison keys are normalized. Output retains a source spelling.
No predicted reading or held-out reference is used as an extra vote.
"""

from __future__ import annotations

import csv
import gzip
import json
import os
import re
import runpy
from collections import Counter, defaultdict
from hashlib import sha256
from pathlib import Path

SOURCES = {
    "inputs/kanalizer.jsonl": "554dcec40d62afa1a482174c62ba503b1c9b875278f307d91afa4c1a4770dbeb",
    "inputs/eiyomi/data/dataset_relabeled.jsonl": "5d2b5bc0445ce7f31104299bcd33b79cdd361848a87b6386aeb8b12e9670a149",
    "inputs/cmudict/cmudict.dict": "81917843c7f44ce2b094ac63873c2c7a4cf802040792c455ba3ca406891c3d22",
}
GENERATORS = ("kanalizer", "eiyomi")
V_FORMS = (("ヴァ", "バ"), ("ヴィ", "ビ"), ("ヴェ", "ベ"), ("ヴォ", "ボ"), ("ヴ", "ブ"))
E_I = re.compile(r"([エケゲセゼテデネヘベペメレェ])イ")


def variants(kana, phones):
    if "V" in phones:
        for old, new in V_FORMS:
            kana = kana.replace(old, new)
    if "EY" in phones:
        kana = E_I.sub(r"\1ー", kana)
    return kana


def difference(x, y, phones):
    if x == y:
        return "exact"
    if x + "ー" == y or y + "ー" == x:
        return "final"
    # Only a single length mark may differ. Do not collapse arbitrary vowels,
    # shifted length marks, geminates or small kana.
    if abs(len(x) - len(y)) == 1 and x.replace("ー", "") == y.replace("ー", ""):
        short, long = sorted((x, y), key=len)
        if any(long[:i] + long[i + 1 :] == short for i, c in enumerate(long) if c == "ー"):
            return "internal"
    if variants(x, phones) == variants(y, phones):
        return "variant"
    return None


def usage_tables():
    def rows(name):
        with gzip.open("models/" + name + ".tsv.gz", "rt", encoding="utf-8") as stream:
            for key, *values in csv.reader(stream, delimiter="\t"):
                yield key, tuple(map(int, values))

    # Japanese usage breaks ties only between readings of the *same* word.
    # The counts from the two Wikipedia tables overlap.
    frequency = dict(rows("ja"))
    spans = dict(rows("usage"))

    def evidence(k):
        freq, title, parts = frequency.get(k, (0, 0, 0))
        count = spans.get(k, (0,))[0]
        return freq, title, max(count, parts)

    return evidence


def preferred(x, y, evidence):
    for k, other in ((x, y), (y, x)):
        f, title, count = evidence(k)
        f2, title2, count2 = evidence(other)
        if f >= 250 and f >= f2 + 60 and count >= count2:
            return k
        if f >= f2 and count >= max(4, 4 * count2) and title >= title2:
            return k
    return None


def compatible(k, pronunciations, phonetic):
    if phonetic(k, pronunciations):
        return True
    # Account for one written kana that represents the entire final cluster.
    # The expanded form exists only in the consonant alignment check.
    if k.endswith("ツ") and all(p[-2:] == ["T", "S"] for p in pronunciations):
        return phonetic(k[:-1] + "トス", pronunciations)
    if k.endswith("ズ") and all(p[-2:] == ["D", "Z"] for p in pronunciations):
        return phonetic(k[:-1] + "ドズ", pronunciations)
    return False


def select(word, x, y, pronunciations, lexicon, evidence, phonetic):
    """lexicon maps kana to the number of distinct Japanese source families."""
    if not pronunciations:
        return None
    phones = pronunciations[0]
    group = difference(x, y, phones)
    # Require an unambiguous Japanese attestation of one generator's exact
    # spelling when the two disagree on more than a spelling convention.
    if lexicon:
        matches = set(lexicon) & {x, y}
        if len(matches) == 1:
            k = matches.pop()
            if len(lexicon) == 1 and (compatible(k, pronunciations, phonetic) or lexicon[k] >= 2):
                return k, "lexicon"
        if not group or not set(lexicon).issubset({x, y}):
            return None
    if not group or len({tuple(p) for p in pronunciations}) != 1:
        return None
    if group == "exact":
        choice = x
    elif group == "final" and phones[-1] == "IY" and word.endswith(("y", "ee", "ski")):
        choice = max((x, y), key=len)
    elif group == "internal" and min(len(x), len(y)) <= 3:
        # Short strings frequently pick up counts for unrelated loanwords.
        return None
    else:
        choice = preferred(x, y, evidence)
        if not choice and group == "variant":
            # eiyomi consistently writes V with バ行 and EY with a long mark.
            choice = y
        if not choice and group == "final" and phones[-1] == "ER" and word.endswith(("er", "or")):
            choice = max((x, y), key=len)
    if choice and compatible(choice, pronunciations, phonetic):
        return choice, group
    return None


def expand(root, fixed, units, audit):
    previous = Path.cwd()
    try:
        os.chdir(root)
        return _expand(fixed, units, audit)
    finally:
        os.chdir(previous)


def _expand(fixed, units, audit):
    for source, digest in SOURCES.items():
        if sha256(Path(source).read_bytes()).hexdigest() != digest:
            raise ValueError(f"Unexpected source revision: {source}")
    # Reuse the experiment's kana and CMU checks as well as its IME readers.
    prep = runpy.run_path("scripts/prepare.py")
    cmu = prep["read_cmu"]()
    evidence = usage_tables()
    with (prep["FT"] / "data/exclude.tsv").open(encoding="utf-8") as file:
        excluded = {(w, prep["kata"](k)) for w, k in csv.reader(file, delimiter="\t")}
    pairs = defaultdict(lambda: defaultdict(set))
    for source, word, kana in prep["read_sources"]():
        word = word.lower()
        if not prep["WORD"](word):
            continue
        kana = prep["kata"](kana)
        if prep["clean"](kana):
            pairs[word][source].add(kana)
    added = {}
    letters = {c.lower(): fixed[c] for c in "Abcdefghijklmnopqrstuvwxyz"}
    blocked = {w.lower() for w in units} | set(fixed)
    groups = Counter()
    benchmark = Counter()
    examples = []
    for word, sources in sorted(pairs.items()):
        lexicon = Counter(k for tag in prep["LEX"] for k in sources.get(tag, ()))
        if not any(source in sources for source in GENERATORS):
            # Accept a non-CMU initialism only if the Japanese sources are
            # unanimous and their transcription spells out every letter.
            if word in blocked or word.upper() in fixed or word in cmu or len(lexicon) != 1:
                continue
            spelling = "".join(letters[c] for c in word)
            if lexicon[spelling] >= 2 and (word, spelling) not in excluded:
                added[word.upper()] = spelling
                groups["spelled"] += 1
                examples.append((word.upper(), spelling, "spelled", "", ""))
            continue
        if not all(len(sources.get(source, ())) == 1 for source in GENERATORS):
            continue
        x, y = (next(iter(sources[source])) for source in GENERATORS)
        if len(word) < 4 or any(
            (word, k) in excluded or len(k) > 1.55 * len(word) + 1 for k in (x, y)
        ):
            continue
        args = word, x, y, cmu.get(word)
        # A proxy test independent of the fixed lookup and its training
        # split. Hide the Japanese entries, even on previously fixed words.
        reference = [k for k, n in lexicon.items() if n >= 2]
        if len(reference) == 1:
            gold = reference[0]
            benchmark["available"] += 1
            benchmark["raw_match"] += x == gold
            guess = select(*args, {}, evidence, prep["phonetic"])
            if guess:
                kana, how = guess
                benchmark["checked"] += 1
                benchmark["matched"] += kana == gold
                benchmark["raw_matched_selected"] += x == gold
                benchmark[how + "_checked"] += 1
                benchmark[how + "_matched"] += kana == gold
                benchmark[how + "_raw"] += x == gold
                benchmark["long_relaxed"] += kana.replace("ー", "") == gold.replace("ー", "")
                benchmark["raw_long_relaxed"] += x.replace("ー", "") == gold.replace("ー", "")
        if word in blocked:
            continue
        selected = select(*args, lexicon, evidence, prep["phonetic"])
        if selected:
            kana, group = selected
            added[word] = kana
            groups[group] += 1
            examples.append((word, kana, group, x, y))
    audit.mkdir(parents=True, exist_ok=True)
    with (audit / "additions.tsv").open("w", encoding="utf-8") as f:
        print("word", "kana", "reason", "voicevox", "eiyomi", file=f, sep="\t")
        for row in examples:
            print(*row, file=f, sep="\t")
    (audit / "validation.json").write_text(
        json.dumps({"additions": groups, "masked_validation": benchmark}, sort_keys=True, indent=2)
        + "\n"
    )
    print(dict(groups), dict(benchmark), flush=True)
    return added
