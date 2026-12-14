"""Offline host for the shared C++ Mecari reader. No compiler is needed."""

from __future__ import annotations

import gzip
import re
from functools import lru_cache
from pathlib import Path
from threading import RLock

DATA = Path(__file__).with_name("mecari_data")
TABLES = (
    "romaji.bin",
    "foreign_to_kana.bin",
    "base.bin",
    "rank.bin.gz",
    "corrections.tsv",
    "units.tsv",
)
# Keep in sync with englishPattern in browser/src/frontend/split.ts.
# Only a numeric prefix permits a power or a rate. An ordinary link needs
# letters on both sides, so punctuation, fractions and ranges stay outside.
_NUMBER = r"(?<![\d,.])(?:\d{1,3}(?:,\d{3})+|\d+)(?:\.\d+)?[ \t　]*"
_COMPOUND_UNIT = (
    r"[a-zA-Z]+(?:[23]?[ \t　]*/[ \t　]*[a-zA-Z]+[23]?|[23])"
    r"(?![a-zA-Z\d_']|[ \t　]*[-/]|[.,]\d)"
)
# Do not mistake the start of an identifier (e.g. s12 in 3m/s12)
# for a complete denominator if the compound-unit match failed.
_WORDS = (
    r"[a-zA-Z'][a-zA-Z' \t　]*(?:[-/][ \t　]*"
    r"(?![a-zA-Z]+(?:[\d_]|[.,]\d))[a-zA-Z][a-zA-Z' \t　]*)*"
)
SPAN = re.compile(rf"{_NUMBER}(?:{_COMPOUND_UNIT}|{_WORDS})|{_WORDS}", re.ASCII)
_LETTER = re.compile("[a-zA-Z]")
_LOCK = RLock()


class Mecari:
    def __init__(self, data: Path = DATA):
        import wasmtime as wasm

        engine = wasm.Engine()
        store = self.store = wasm.Store(engine)
        store.set_wasi(wasm.WasiConfig())
        linker = wasm.Linker(engine)
        linker.define_wasi()
        linker.define_func(
            "env",
            "emscripten_notify_memory_growth",
            wasm.FuncType([wasm.ValType.i32()], []),
            lambda _: None,
        )
        module = wasm.Module.from_file(engine, str(data / "reader.wasm"))
        exports = self.exports = linker.instantiate(store, module).exports(store)
        exports["_initialize"](store)
        for index, name in enumerate(TABLES):
            blob = (data / name).read_bytes()
            if name.endswith(".gz"):
                blob = gzip.decompress(blob)
            # Native tables contain views into these instance-owned allocations.
            if not exports["initialize_reader"](store, index, self._put(blob), len(blob)):
                raise ValueError(f"Invalid Mecari data: {name}")

    def _put(self, data: bytes) -> int:
        ptr = self.exports["malloc"](self.store, max(1, len(data)))
        if not ptr:
            raise MemoryError("Mecari WASM allocation failed")
        self.exports["memory"].write(self.store, data, ptr)
        return ptr

    def read(self, span: str) -> str:
        with _LOCK:
            raw = span.encode("utf-8")
            address = self._put(raw)
            try:
                offset = self.exports["read_span"](self.store, address, len(raw))
                end = offset + self.exports["result_size"](self.store)
                return self.exports["memory"].read(self.store, offset, end).decode("utf-8")
            finally:
                self.exports["free"](self.store, address)


@lru_cache(maxsize=1)
def _reader() -> Mecari:
    return Mecari()


def transliterate(text: str) -> str:
    """Process matches in NFKC text. Never merge through line breaks."""

    def replace(match: re.Match[str]) -> str:
        span = match.group()
        if not _LETTER.search(span):
            return span
        with _LOCK:
            return _reader().read(span)

    return SPAN.sub(replace, text)
