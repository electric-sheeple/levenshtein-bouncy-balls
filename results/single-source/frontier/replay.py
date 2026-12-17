"""Recreate D3 in a new directory without modifying the solver or its build."""
import argparse
import csv
import hashlib
import random
import subprocess
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
D2 = "f6e34ce15f408785ec38f2167a799b0de0a7faf5"


def snapshot(path, commit=D2):
    return subprocess.check_output(["git", "show", f"{commit}:{path}"], cwd=HERE)


def spans(spec):
    result = set()
    for part in spec.split():
        limits = part.split("-")
        result.update(range(int(limits[0]), int(limits[-1]) + 1))
    return result


# One-based, inclusive lines of D2. Mixed expressions count once, not once per backend.
CPU = spans("""63-64 66 71 120 150-152 161 168 189 212-215 295-297 402 452 475-476
               501-502 505-506 602-603 612 614-618 620 629-879 975 985""")
GPU = spans("""159 162 194 219-221 226 231 278-279 352-356 378 383 405 417-419
               431-433 436-438 462-466 480-485 525 527-529 534 881-954 967-968 986""")


def classify(changes):
    cpu, gpu = CPU.copy(), GPU.copy()
    # A helper with one remaining user is no longer shared. Leave any unused
    # private branches in their original bucket: the source is still there.
    if "wave" in changes:  # CPU no longer stages a column
        gpu.update(spans("""371 381 384-387 396-409 421 424-425 430-440 456-468 514-538""") - CPU)
    if "circle" in changes:
        gpu.update(spans("302-320"))
    if "row" in changes:  # GPU no longer uses short strips, unsplit masks or a local finish
        cpu.update(spans("""69-70 188 193 204 222 232 286-287 290-292 324-330
                            375 446 541-555 559-591 977-978""") - GPU)
    if "run" in changes:
        cpu.update(spans("62 110-115 594-627 969") - GPU)
    if "seam" in changes:
        cpu.add(526)  # only the local sweep now bypasses the seam
    return cpu, gpu


def reconstruct(base, edits, row):
    cpu, gpu = classify(row["changes"].split())
    # Preserve the original line numbers for attribution. Changes within a
    # namespace inherit its owner. The two new branches at 526 have different owners.
    lines = list(enumerate(base.splitlines(keepends=True), 1))
    for start, end, names, replacement in reversed(edits):
        if row["variant"] not in names:
            continue
        anchors = (526, 527) if start == 526 else [start] * len(replacement)
        lines[start - 1:end] = zip(anchors, replacement, strict=True)

    source = "".join(text for _, text in lines).encode()
    if hashlib.sha256(source).hexdigest() != row["sha256"]:
        raise ValueError(f"Source mismatch: {row['variant']}")
    counts = Counter()
    comment = False
    for i, line in lines:
        if line.lstrip().startswith("/*"):
            comment = True
        if comment:
            comment = "*/" not in line
        elif line.partition("//")[0].strip():
            if i in cpu or i in gpu:
                counts["cpu_only" if i in cpu else "gpu_only"] += 1
            else:
                counts["shared_core" if 73 <= i < 629 else "shared_setup"] += 1
    for key in ("shared_core", "shared_setup", "cpu_only", "gpu_only"):
        if counts[key] != int(row[key]):
            raise ValueError(f"Line attribution mismatch: {row['variant']} {key} {counts[key]}")
    return source


def write_inputs(out):
    # The driver generates a second, random-letter list of the same lengths.
    shapes = {
        "bands": [2049, 1025, 960, 769, 704, 640, 577, 513, 447, 385,
                  383, 321, 319, 257, 193, 159, 129, 97, 88, 65],
        "spill": [433] * 4 + [33] * 65 + [29] * 65,
    }
    for name, lengths in shapes.items():
        rng = random.Random("workmap-" + name)
        stem = rng.choices("acgt", k=max(lengths))
        words = []
        for i, n in enumerate(lengths):
            word = stem[:n] if i % 4 else rng.choices("acgt", k=n)
            for k in rng.sample(range(n), max(1, n // 12)):
                word[k] = rng.choice("ACGT")
            words.append("".join(word))
        rng.shuffle(words)
        (out / f"{name}.txt").write_text("\n".join(words) + "\n")
    rng = random.Random(914)
    words = ["".join(rng.choices(abc, k=n)) for abc, n in [("ABCD", 385), ("wxyz", 321)] for _ in range(9)]
    (out / "disjoint.txt").write_text("\n".join(words) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path, help="new source directory, e.g. build/d3")
    out = parser.parse_args().out
    base = snapshot("levenshtein.cpp").decode()
    # @@ first last variant ...  followed by replacement lines (none for deletion).
    edits = []
    for block in (HERE / "edits.txt").read_text().split("@@ ")[1:]:
        header, *replacement = block.splitlines(keepends=True)
        start, end, *names = header.split()
        edits.append((int(start), int(end), names, replacement))
    batches = {key: ["final"] for key in "ABCG"}
    sources = {}
    with (HERE / "variants.tsv").open() as manifest:
        for row in csv.DictReader(manifest, delimiter="\t"):
            name = row["variant"]
            sources[name] = reconstruct(base, edits, row)
            if name != "final":
                batches[row["batch"]].append(name)
    sources["baseline"] = snapshot("levenshtein.cpp", "145013d")
    sources["initial"] = snapshot("levenshtein.cpp", "54b8b32")
    batches["ref"] = ["final", "baseline", "initial"]

    out.mkdir(parents=True)
    for path in ("CMakeLists.txt", "check.cpp", "experiments/entries.cmake",
                 "bench/compare.cpp", "bench/compare.cmake", "bench/list.hpp"):
        (out / path).parent.mkdir(exist_ok=True)
        (out / path).write_bytes(snapshot(path))
    with (out / "experiments/entries.cmake").open("a") as entries:
        for name, source in sources.items():
            filename = "levenshtein.cpp" if name == "final" else f"{name}.cpp"
            (out / filename).write_bytes(source)
            if name != "final":
                print(f"set(lev_{name} {filename})", file=entries)
    for batch, names in batches.items():
        (out / f"{batch}.list").write_text(";".join(names) + "\n")
    write_inputs(out)


if __name__ == "__main__":
    main()
