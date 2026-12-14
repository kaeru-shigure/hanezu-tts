"""Refresh the browser cache keys and sizes after editing shared assets."""

import json
from hashlib import sha256
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "src/hanezu_tts/mecari_data"
BROWSER = ROOT / "browser"
LABELS = {
    "reader.wasm": "Mecari 読み変換",
    "romaji.bin": "ローマ字変換表",
    "foreign_to_kana.bin": "英語の読みモデル",
    "base.bin": "英語の読み候補生成",
    "rank.bin.gz": "読み候補の評価モデルと頻度表",
    "corrections.tsv": "英語の固定読み",
    "units.tsv": "単位の読み",
}


def save(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def main():
    lock_path = BROWSER / "assets.lock.json"
    manifest_path = BROWSER / "public/assets/manifest.json"
    lock = json.loads(lock_path.read_text(encoding="utf-8"))
    assets = json.loads(manifest_path.read_text(encoding="utf-8"))["assets"]
    assets = [a for a in assets if not a["file"].startswith("mecari/")]
    for name, label in LABELS.items():
        file = "mecari/" + name
        assets.append(
            {"id": file + ":0", "file": file, "part": 0, "label": label, "group": "英語辞書"}
        )
    for asset in assets:
        file = asset["file"]
        if file.startswith("mecari/"):
            path = DATA / Path(file).name
            source = path.relative_to(ROOT).as_posix()
        elif file.startswith("runtime/hanezu_rt"):
            path = BROWSER / "public" / file
            source = "hanezu-rt/dist (prebuilt, unused English inference exports removed)"
        else:
            continue
        blob = path.read_bytes()
        digest = sha256(blob).hexdigest()
        asset.update(url=file + "?v=" + digest[:16], bytes=len(blob))
        lock[file] = {"bytes": len(blob), "source": source, "sha256": digest}
    version = sha256(json.dumps(assets, sort_keys=True).encode()).hexdigest()[:32]
    save(lock_path, lock)
    save(manifest_path, {"version": version, "assets": assets})


if __name__ == "__main__":
    main()
