import runpy
import unittest
from pathlib import Path

# Exercise the pure selection rules without the training corpus.
expansion = runpy.run_path(str(Path(__file__).parents[1] / "mecari/expand.py"))
difference, select = expansion["difference"], expansion["select"]


def usage(_):
    return 0, 0, 0


def supported(*args):
    return True


class TestSelection(unittest.TestCase):
    def test_comparison_keys(self):
        self.assertEqual(difference("シティ", "シティー", ["IY"]), "final")
        self.assertEqual(difference("ポリース", "ポリス", ["IY"]), "internal")
        self.assertEqual(difference("ギヴィング", "ギビング", ["V"]), "variant")
        self.assertEqual(difference("レイト", "レート", ["EY"]), "variant")
        for pair in [
            ("レイト", "レート"),
            ("ギヴィング", "ギビング"),
            ("シート", "シット"),
            ("ボール", "ボルー"),
            ("コード", "コート"),
            ("キョウ", "キヨウ"),
            ("チーム", "ティーム"),
        ]:
            self.assertIsNone(difference(*pair, []), pair)

    def test_keep_attested_spelling(self):
        args = ("city", "シティ", "シティー", [["S", "IH", "T", "IY"]])
        self.assertEqual(select(*args, {}, usage, supported), ("シティー", "final"))
        self.assertEqual(select(*args, {"シティ": 2}, usage, supported), ("シティ", "lexicon"))
        self.assertIsNone(select(*args, {}, usage, lambda *args: False))
        self.assertIsNone(
            select("least", "リスト", "リースト", [["L", "IY", "S", "T"]], {}, usage, supported)
        )

    def test_unresolved_readings(self):
        self.assertIsNone(
            select(
                "lead",
                "リード",
                "レッド",
                [["L", "IY", "D"], ["L", "EH", "D"]],
                {},
                usage,
                supported,
            )
        )
        self.assertIsNone(select("took", "トゥック", "トゥック", [], {}, usage, supported))
        self.assertIsNone(
            select(
                "energy",
                "エナジー",
                "エナジー",
                [["EH", "N", "ER", "JH", "IY"]],
                {"エネルギー": 2},
                usage,
                supported,
            )
        )
