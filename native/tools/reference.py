"""Generate the *test-only* reference from a checkout of the pinned PC reconstruction."""
import hashlib
from pathlib import Path
import sys

PIN = "ac462c8c2cabd937fe97f918df8a4d317668b6fe"
sources = {
    "stats": ("0819-m15b-stats/cef58a4410165453_m15b_stats.cpp",
              "f4baa655bd67799bfcb031a98a59eca2cc82cc482828b1bf737e53da38707597"),
    "leaves": ("0820-m15b-rules-leaves/2aa3a29bbf386617_m15b_rules_leaves.cpp",
               "d00e8eaebe76be4b4396c223fbe8ba4474a528a319bf3b7fbcaf99471594a38b")
}


def generate(root):
    docs = {}
    for key, (path, digest) in sources.items():
        content = (root / "src/derived" / path).read_text(encoding="utf-8").rstrip("\n") + "\n"
        if hashlib.sha256(content.encode()).hexdigest() != digest:
            raise ValueError("Expected unmodified upstream source at " + PIN)
        docs[key] = content.splitlines(True)
    yield "// Test only. swkotor1-reconstruction " + PIN + " (see NOTICE-reconstruction.txt)\n"
    for key, ranges in (
        ("stats", [(85,106)]),
        ("leaves", [(72,73),(129,147),(158,181),(263,279)]),
        ("stats", [(319,322),(340,369),(394,416),(485,496),(507,530),(686,908),(922,948)])
    ):
        for first, last in ranges:
            yield "".join(docs[key][first-1:last]).replace("__fastcall ","")+"\n"


if __name__ == "__main__":
    Path(sys.argv[2]).write_text("".join(generate(Path(sys.argv[1]))),encoding="utf-8")
