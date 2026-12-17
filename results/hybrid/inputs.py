"""Generate larger D4 inputs from the pinned 72-word list. Run from the repository root."""
from pathlib import Path
import sys


def generate(out):
    original = Path("third_party/languages/levenshtein/levenshtein-words.txt").read_bytes().splitlines()
    out.mkdir(parents=True, exist_ok=True)
    words = []
    # Each batch is a permutation of the alphabet: every within-batch distance
    # is unchanged. The shifts avoid duplicates even among equal-length runs.
    groups = (b"abcdefghijklmnopqrstuvwxyz", b"ABCDEFGHIJKLMNOPQRSTUVWXYZ", b"0123456789")
    for shift in (0, 2, 5, 8):
        table = bytes.maketrans(b"".join(groups), b"".join(g[shift:] + g[:shift] for g in groups))
        words.extend(w.translate(table) for w in original)
    # Keep one tall group, replacing the other 27 long words with medium words.
    medium = original + [w[:250] if len(w) > 320 else w for w in words[len(original):]]
    for name, rows in (("2x", words[:2 * len(original)]), ("3x", words[:3 * len(original)]),
                       ("4x", words), ("medium", medium)):
        assert len(rows) == len(set(rows))
        (out / f"{name}.txt").write_bytes(b"\n".join(rows) + b"\n")


if __name__ == "__main__":
    generate(Path(sys.argv[1]))
