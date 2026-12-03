"""Scoring for tools/pocsag_inject.py. Pure Python, so tests/pocsag_score_tests.py runs without numpy or a decoder.

A sent page is (capcode, function, kind, text). A decoded page is a dict with "capcode", "function" and "text". Matching is
one to one on (capcode, function, normalised text): only that is a success, and each sent page can be matched once. Every
decoded page lands in exactly one class:

  exact        matches a sent page not matched yet (counted as "received")
  duplicate    matches a sent page whose copies are all matched already
  wrong_field  the text of a sent page under another address or function
  partial      a sent page's address and function with only the start of its text (possibly none of it)
  wrong_text   a sent address with any other content
  phantom      anything else; with no sent pages (noise only) every decoded page

Normalisation: trailing control characters (NUL, ETX, EOT, ETB, SOH, STX), the same written as <NUL> style tokens by
multimon-ng, and trailing spaces are removed. Nothing else is changed. The message type (alpha or numeric) is not compared,
because the replay runner does not report it.
"""
from __future__ import annotations

import re
from collections import Counter

CLASSES = ("received", "duplicate", "wrong_field", "partial", "wrong_text", "phantom")
BAD = ("wrong_field", "partial", "wrong_text", "phantom")

_TRAILING = re.compile(r"(?:<(?:NUL|SOH|STX|ETX|EOT|ETB)>|[\x00-\x04\x17 ])+$")


def normalise(text: str) -> str:
    return _TRAILING.sub("", text)


def score(pages: list[dict], sent: list[tuple]) -> dict:
    keys = [(capcode, function, normalise(text)) for capcode, function, _, text in sent]
    left = Counter(keys)
    out = {"sent": len(keys), **{c: 0 for c in CLASSES}}
    for page in pages:
        capcode, function, text = page["capcode"], page["function"], normalise(page["text"])
        key = (capcode, function, text)
        if left[key] > 0:
            left[key] -= 1
            kind = "received"
        elif key in left:
            kind = "duplicate"
        elif text and any(text == t for _, _, t in keys):
            kind = "wrong_field"
        elif any(capcode == c and function == f and t.startswith(text) for c, f, t in keys):
            kind = "partial"
        elif any(capcode == c for c, _, _ in keys):
            kind = "wrong_text"
        else:
            kind = "phantom"
        out[kind] += 1
    out["missed"] = out["sent"] - out["received"]
    return out


def adapter_centre_hz(rail: str, true_offset_hz: float) -> float:
    """Where the host front end of an outside decoder is tuned. "nominal" is what the Tab5 decoder is given (0 Hz, the
    carrier error unknown); "oracle" hands over the injected offset and is a diagnostic, never a like-for-like result."""
    if rail == "nominal":
        return 0.0
    if rail == "oracle":
        return true_offset_hz
    raise ValueError(f"unknown rail {rail!r}")
