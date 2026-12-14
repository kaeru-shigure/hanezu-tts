import json
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

from hanezu_tts.frontend import normalize_text, split_sentences
from hanezu_tts.mecari import DATA, SPAN, TABLES, Mecari


def rows(table):
    for line in (DATA / table).read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#"):
            yield line.split("\t")


class TestMecari(unittest.TestCase):
    def test_frontend(self):
        for text, expected in json.loads(
            Path(__file__).with_name("mecari.json").read_text(encoding="utf-8")
        ):
            with self.subTest(text=text):
                self.assertEqual(split_sentences(text), expected)

    def test_fixed_readings(self):
        for word, kana in rows("corrections.tsv"):
            self.assertEqual(normalize_text(word), kana, word)

    def test_measures(self):
        for unit, kana in rows("units.tsv"):
            self.assertEqual(normalize_text("5 " + unit), "ゴ" + kana, unit)

    def test_boundaries(self):
        self.assertEqual(normalize_text("1\nkg", preserve_newlines=True), "1\nキログラム")
        for token in ("USB-C", "TCP/IP", "A-B/C", "A / B", "A - N", "5 GiB / s", "5 km/h", "3m2"):
            self.assertIsNotNone(SPAN.fullmatch(token), token)
        for token in ("5/2", "64-bit", "5-2", "A/\nB", "A-\nB"):
            self.assertIsNone(SPAN.fullmatch(token), token)
        self.assertEqual(normalize_text("A -\nB", preserve_newlines=True), "エー -\nビー")
        self.assertEqual(normalize_text("A/\nB", preserve_newlines=True), "エー/\nビー")
        long_name = "word" + "'s" * 2000
        self.assertEqual(normalize_text(long_name), long_name)
        self.assertEqual(normalize_text("A" * 60), "A" * 60)
        self.assertEqual(split_sentences("1 kg hello", limit=6), ["イチキログラ", "ム ハロー"])

    def test_productive_units(self):
        self.assertEqual(
            normalize_text("5 miles\nper hour", preserve_newlines=True),
            "ゴマイル\nパー アワー",
        )
        self.assertEqual(normalize_text("5 miles per hour"), "ゴマイルマイジ")
        with TemporaryDirectory() as directory:
            root = Path(directory)
            for filename in ("reader.wasm", *TABLES):
                if filename != "units.tsv":
                    (root / filename).write_bytes((DATA / filename).read_bytes())
            (root / "units.tsv").write_text("GBps\tカスタム\n", encoding="utf-8")
            reader = Mecari(root)
            self.assertEqual(reader.read("3GBps"), "サンカスタム")
            self.assertEqual(reader.read("3Gbps"), "サンギガビットマイビョウ")

    def test_external_corrections(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            for filename in ("reader.wasm", *TABLES):
                if filename != "corrections.tsv":
                    (root / filename).write_bytes((DATA / filename).read_bytes())
            (root / "corrections.tsv").write_text(
                "example\tサンプル\nJAXA\tカスタム\nfyi\tオシラセ\nusb-c\tコネクタ\nA/B\tテスト\n",
                encoding="utf-8",
            )
            reader = Mecari(root)
            self.assertEqual(reader.read("Example"), "サンプル")
            self.assertEqual(reader.read("JAXA FYI GB"), "カスタム オシラセ ギガバイト")
            self.assertEqual(reader.read("USB-C A/B"), "コネクタ テスト")
            self.assertEqual(reader.read("USB - C A / B"), "コネクタ テスト")
            (root / "corrections.tsv").write_text(
                "duplicate\tア\nduplicate\tイ\n", encoding="utf-8"
            )
            with self.assertRaisesRegex(ValueError, "corrections.tsv"):
                Mecari(root)
