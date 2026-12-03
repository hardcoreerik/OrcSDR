"""Regression tests for tools/pocsag_score.py. Run: python -m unittest discover -s tests -p pocsag_score_tests.py"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import pocsag_score as s  # noqa: E402

SENT = [(1234563, 3, "alpha", "0001 ALPHA PAGE"), (1234563, 3, "alpha", "0002 ALPHA PAGE")]


def page(text, capcode=1234563, function=3):
    return {"capcode": capcode, "function": function, "text": text}


class ScoreTests(unittest.TestCase):
    def check(self, pages, sent=SENT, **want):
        got = s.score(pages, sent)
        for name in s.CLASSES:
            self.assertEqual(got[name], want.get(name, 0), f"{name} in {got}")
        self.assertEqual(sum(got[n] for n in s.CLASSES), len(pages), "each decoded page is classified exactly once")
        self.assertEqual(got["missed"], len(sent) - got["received"])

    def test_exact(self):
        self.check([page("0002 ALPHA PAGE"), page("0001 ALPHA PAGE")], received=2)

    def test_right_text_wrong_address_is_not_a_success(self):
        self.check([page("0001 ALPHA PAGE", capcode=1234560)], wrong_field=1)

    def test_right_text_wrong_function_is_not_a_success(self):
        self.check([page("0001 ALPHA PAGE", function=1)], wrong_field=1)

    def test_duplicate_counts_once(self):
        self.check([page("0001 ALPHA PAGE")] * 3, received=1, duplicate=2)

    def test_repeated_sent_payload_matches_each_copy(self):
        self.check([page("SAME")] * 3, sent=[(1234563, 3, "alpha", "SAME")] * 2, received=2, duplicate=1)

    def test_missed(self):
        self.check([])

    def test_partial(self):
        self.check([page("0001 ALP"), page("")], partial=2)

    def test_corrupted_content(self):
        self.check([page("0001 ALPHA PAGF"), page("0001 ALPHA PAGE AND MORE")], wrong_text=2)

    def test_phantom(self):
        self.check([page("ZZZ", capcode=42)], phantom=1)

    def test_noise_only(self):
        self.check([page("ZZZ", capcode=42), page("")], sent=[], phantom=2)

    def test_trailing_padding_is_ignored(self):
        self.check([page("0001 ALPHA PAGE\x04\x00"), page("0002 ALPHA PAGE<EOT><NUL> ")], received=2)


class RailTests(unittest.TestCase):
    def test_nominal_rail_never_sees_the_true_offset(self):
        self.assertEqual(s.adapter_centre_hz("nominal", 4500.0), 0.0)

    def test_oracle_rail_does(self):
        self.assertEqual(s.adapter_centre_hz("oracle", 4500.0), 4500.0)

    def test_unknown_rail(self):
        with self.assertRaises(ValueError):
            s.adapter_centre_hz("blind", 0.0)


if __name__ == "__main__":
    unittest.main()
