"""Fetch pinned dependencies for the optional WASM build."""

import subprocess
import tarfile
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

I = Path(".")
REPOS = [
    ("google/mecari", "5faf9a60aa70ca7433ed476d7a0a80c22f476b5a", "mecari"),
    ("google/subako-nlp", "dd8a8503b89a698cacf761ce489f62c8655f1676", "subako-nlp"),
    ("abseil/gloop", "c26a6fedb616e9660113d83fdb9c7e0cf7f34d89", "gloop"),
    ("abseil/abseil-cpp", "e92c357f19dfd9c2390d388aaa98e72adb2abac0", "abseil-cpp"),
    ("google/flatbuffers", "v25.12.19", "flatbuffers"),
    ("Cyan4973/xxHash", "v0.8.3", "xxHash"),
    ("s-yata/marisa-trie", "v0.3.1", "marisa"),
]


def download(url, dest):
    subprocess.run(["curl", "-fsSL", "--retry", "3", url, "-o", dest], check=True)


def checkout(row):
    repo, sha, folder = row
    dest = I / folder
    if dest.exists():
        if (dest / ".git").exists():
            head = subprocess.check_output(
                ["git", "-C", dest, "rev-parse", "HEAD"], text=True
            ).strip()
            if head != sha:
                raise RuntimeError(f"{dest}: expected {sha}, found {head}")
        return
    with tempfile.TemporaryDirectory(dir=I) as tmp:
        archive = Path(tmp) / "source.tar.gz"
        download(f"https://codeload.github.com/{repo}/tar.gz/{sha}", archive)
        with tarfile.open(archive) as bundle:
            bundle.extractall(tmp, filter="data")
        [root] = [p for p in Path(tmp).iterdir() if p.is_dir()]
        root.rename(dest)


def fetch():
    with ThreadPoolExecutor(4) as pool:
        list(pool.map(checkout, REPOS))
