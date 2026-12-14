"""Export the fixed reader parameters from the readings-valid experiment.
No data fetching, model fitting or dictionary merging at package install time.
"""

import argparse
import csv
import gzip
import json
import shutil
import struct
from collections import defaultdict
from pathlib import Path

import expand
import manifest

HERE = Path(__file__).resolve().parent

DATA = HERE.parent / "src/hanezu_tts/mecari_data"


def rows(models, name):
    with gzip.open(models / (name + ".tsv.gz"), "rt", encoding="utf-8") as f:
        yield from csv.reader(f, delimiter="\t")


def rank(root):
    models = root / "models"
    # Dictionaries are serialized separately from the Wasm and read in-place.
    ja = {w: tuple(map(int, v)) for w, *v in rows(models, "ja")}
    usage = {w: tuple(map(int, v)) for w, *v in rows(models, "usage")}
    en = {w: int(f) for w, f in rows(models, "en")}
    cmu = defaultdict(list)
    for w, ph in rows(models, "cmu"):
        cmu[w].append(bytes(map(int, ph.split())))
    phone = [line.split() for line in (models / "phone_model.tsv").read_text().splitlines()]
    model = json.loads((models / "boost.json").read_text())
    assert model["selection"] == ["weak", 60] and len(model["columns"]) == 50
    with gzip.GzipFile(DATA / "rank.bin.gz", "wb", mtime=0) as out:

        def write(fmt, *vals):
            out.write(struct.pack("<" + fmt, *vals))

        def writebytes(blob):
            write("B", len(blob))
            out.write(blob)

        out.write(b"HRK1")
        keys = sorted(ja.keys() | usage.keys())
        write("I", len(keys))
        for k in keys:
            writebytes(bytes(ord(ch) - 0x3000 for ch in k))
            write("7I", *ja.get(k, (0, 0, 0)), *usage.get(k, (0, 0, 0, 0)))
        keys = sorted(cmu.keys() | en.keys())
        write("I", len(keys))
        for w in keys:
            writebytes(w.encode("ascii"))
            write("H", en.get(w, 0))
            writebytes(b"\0".join(cmu.get(w, ())))
        write("I", len(phone))
        for key, val in phone:
            write("Qd", int(key), float(val))
        write("dI", model["prior"], len(model["trees"]))
        for tree in model["trees"]:
            assert len(tree) == 32
            for col, val in tree:
                write("bd", col, val)
    for name in ["base.bin", "foreign_to_kana.bin"]:
        shutil.copyfile(models / name, DATA / name)
    shutil.copyfile(root / "inputs/build-kana/romaji_to_hiragana.bin", DATA / "romaji.bin")


def export_dictionary(root):
    fixed = {}
    # This is deployment data. The test words included here must not be
    # counted as unseen when reporting model accuracy.
    with (root / "data/dataset.tsv").open(encoding="utf-8") as f:
        for r in csv.DictReader(f, delimiter="\t"):
            if r["tier"] in {"dictionary", "supported", "priority", "ime", "it", "tech"}:
                fixed[r["word"]] = r["katakana"].split("/")[0]
    with (HERE / "terms.tsv").open(encoding="utf-8") as f:
        for w, k in csv.reader((l for l in f if not l.startswith("#")), delimiter="\t"):
            fixed[w] = k
    with (DATA / "units.tsv").open(encoding="utf-8") as f:
        units = {w for w, _ in csv.reader((l for l in f if not l.startswith("#")), delimiter="\t")}
    additions = expand.expand(root, fixed, units, HERE.parent / "build/mecari-audit")
    if fixed.keys() & additions.keys():
        raise ValueError("Expansion would override a fixed reading")
    fixed.update(additions)
    with (DATA / "corrections.tsv").open("w", encoding="utf-8") as out:
        for w in sorted(fixed):
            print(w, fixed[w], file=out, sep="\t")
    print(len(fixed), "fixed spellings")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("experiment", type=Path, nargs="?", default=HERE.parent.parent)
    parser.add_argument("--dictionary-only", action="store_true")
    args = parser.parse_args()
    root = args.experiment.resolve()
    DATA.mkdir(exist_ok=True, parents=True)
    export_dictionary(root)
    if not args.dictionary_only:
        rank(root)
    manifest.main()
