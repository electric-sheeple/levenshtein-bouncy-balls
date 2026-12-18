#!/usr/bin/env python3
"""Regenerate docs/classic/map/data.json from checked-in TSVs, or verify it with --check.

Keep matched whole-program runs separate from probes of earlier implementations.
Use the median of the three run medians in each round, then the median of rounds.
"""

import argparse
import csv
import json
from collections import defaultdict
from decimal import Decimal
from pathlib import Path
from statistics import median
from typing import NamedTuple

from entries import RACES, RUNS, medians, read_times

ROOT = Path(__file__).resolve().parent.parent
OUTPUT = ROOT / "docs/classic/map/data.json"
MATCHED = {mode: f"results/myers-packed/{mode}.tsv" for mode in ("changed", "repeat")}
VARIANTS = {"a1": "route-a1", "b": "multicore", "a2": "route-a2", "c": "route-c",
            "final": "final", "mp": "runtime-myers-packed", "control": "runtime-myers-packed-control"}
GPUS = {"rtx-2000e-ada": "ada", "titan-rtx": "titan", "gb10": "gb10-gpu"}
TEAMS = {"ryzen": (1, 8, 16), "i9": (1, 8, 16), "gb10": (1, 10, 20)}
INPUTS = ("words", "letters")


class Trial(NamedTuple):
    source: str
    target: str
    times: dict  # (input, variant) -> µs for one call
    rounds: int
    build: str = ""  # The width sweep has several builds per target.


def trials(source):
    """The route TSVs use one row per variant, except width.tsv (one column per variant)."""
    groups = defaultdict(lambda: defaultdict(dict))
    with (ROOT / source).open(newline="") as table:
        for row in csv.DictReader(table, delimiter="\t"):
            executor = row.get("executor", "omp")
            if executor == "serial":  # Do not mix a serial build with OpenMP/1.
                continue
            device = row.get("device") or row["cpu"]
            target = GPUS[device] if executor == "cuda" else f"{device.split('-')[0]}-{row['workers']}"
            build = row.get("build", "")
            runs = groups[target, build][int(row["round"])]
            if build:
                values = {k: v for k, v in row.items() if k.endswith("_us")}
            else:
                values = {row.get("variant") or row["implementation"]: row["median_us"]}
            for name, value in values.items():
                key = (row["input"], name, int(row["run"]))
                time = Decimal(value)
                if key in runs or key[0] not in INPUTS or key[2] not in RUNS or not time.is_finite() or time <= 0:
                    raise ValueError(f"{source}: invalid run for {target}, {build}, {key}")
                runs[key] = time

    for (target, build), rounds in groups.items():
        samples = [medians(runs) for runs in rounds.values()]
        if any(s.keys() != samples[0].keys() for s in samples):
            raise ValueError(f"{source}: incomplete rounds for {target}, {build}")
        times = {key: float(median(s[key] for s in samples)) for key in samples[0]}
        yield Trial(source, target, times, len(samples), build)


def multicore(target, name):
    """The earlier multicore runs use one file per configuration, with one round."""
    source = f"results/multicore/{name}.tsv"
    _, runs = read_times(ROOT / source, RACES["multicore"])
    return Trial(source, target, medians(runs), 1)


def matched(source):
    runs = {}
    for trial in trials(source):
        if trial.rounds != 4 or trial.target in runs:
            raise ValueError(f"{source}: expected four rounds for {trial.target}")
        routes = [k for k in VARIANTS if trial.target not in GPUS.values() or k not in ("a1", "b")]
        times = {case: {k: trial.times[case, VARIANTS[k]] for k in routes} for case in INPUTS}
        runs[trial.target] = {"rounds": trial.rounds, **times}
    expected = {f"{cpu}-{n}" for cpu, counts in TEAMS.items() for n in counts} | set(GPUS.values())
    if expected != runs.keys():
        raise ValueError(f"{source}: missing or unexpected targets: {expected ^ runs.keys()}")
    return runs


def comparisons():
    """Only compare variants within the same probe; J6 uses two runs of the same binary."""
    probes = defaultdict(list)

    def add(key, route, trial, before, after, *, note="", bundle=False, other=None):
        a, b = before[0], after[0]
        second = other or trial
        times = {case: [trial.times[case, a], second.times[case, b]] for case in INPUTS}
        row = dict(target=trial.target, route=route, before=before[1], after=after[1], **times,
                   source=trial.source, variants=[a, b], kind="bundle" if bundle else "probe", rounds=trial.rounds)
        if other:
            row["source2"] = other.source
        if trial.build:
            row["build"] = trial.build
        if note:
            row["note"] = note
        probes[key].append(row)

    for t in trials("results/route-a1/compare.tsv"):
        add("J1", "a1", t, ("patterns", "Original CPU form"), ("alpaka", "A1"), bundle=True,
            note="Whole programs. Ownership, mask preparation and scan layout all change.")

    for t in trials("results/route-a2/start.tsv"):
        if t.target not in GPUS.values():
            note = "Original one-lane CPU warp, not the current A2."
            if t.target == "gb10-20":
                note += " The static control varied between 2 and 3 ms."
            add("J4", "a2", t, ("original", "Contiguous ranks"), ("dynamic", "Dynamic claims"), note=note)

    for t in trials("results/route-a2/choices.tsv"):
        gpu = t.target in GPUS.values()
        base = "a2" if gpu else "delay"
        add("P1", "a2", t, ("no-run-shortcut", "Full scan"), (base, "Count hits"))
        if gpu:
            add("J7", "a2", t, ("general-warp-index", "General warp index"), (base, "Block index"),
                note="One warp per block in both versions.")
        else:
            add("P3", "a2", t, ("fit-panel", "Swap above 512 B"), (base, "Keep longer pattern"))
            add("J5", "a2", t, ("4096-jobs", "4,096 jobs max"), (base, "96 jobs max"))
            add("L4", "a2", t, ("four-lanes", "4 lanes"), (base, "8 lanes"))
            add("U2", "a2", t, ("32-bit", "32-bit blocks"), (base, "64-bit blocks"))

    native = []
    for t in trials("results/route-a2/width.tsv"):
        if t.build == "native":
            lookup = t.target.startswith("gb10")
            method = "lookup" if lookup else "delay"
            add("L5", "a2", t, (method + "1_us", "1 scan"), (method + "2_us", "Up to 2 scans"),
                note="Native, per-lane lookups." if lookup else "Native, delayed masks.")
            add("U5", "a2", t, ("lookup2_us", "Per-lane lookup"), ("delay2_us", "Delayed masks"),
                note="Native, up to two scans.")
            if t.target != "gb10-1":  # Already included as the width control below.
                native.append(t)
        # One-scan controls for the fixed-width comparison in docs/forms.md.
        if t.target.endswith("-1") and (t.build in ("v4-128", "v4-256-r16", "v4-256-r24", "v4-256-r32")
                                       or (t.target == "gb10-1" and t.build == "native")):
            build = "128-bit adds" if "256" not in t.build else f"256-bit adds, register limit {t.build[-2:]}"
            add("U5", "a2", t, ("lookup1_us", "Per-lane lookup"), ("delay1_us", "Delayed masks"),
                note=f"{build}, one scan.")

    # Complete the native 2 × 2 sweep without renumbering existing Explorer links.
    for t in native:
        add("U5", "a2", t, ("lookup1_us", "Per-lane lookup"), ("delay1_us", "Delayed masks"),
            note="Native, one scan.")

    for n in (1, 8, 16):
        t = multicore(f"ryzen-{n}", f"ryzen-9950x3d/{n}-steps")
        add("L1", "b", t, ("unpacked", "One per lane"), ("packed", "Guarded packing"))
        add("L2", "b", t, ("packed", "One text"), ("interleaved", "Interleave two"))
        add("L3", "b", t, ("interleaved", "Unpaired long scans"), ("alpaka", "Pair + reorder"), bundle=True,
            note="Pair long scans and alternate the tile order together.")

    for suffix, label in (("8", "CPUs 0–7"), ("8-second", "CPUs 8–15")):
        path = "a2c70f1/ryzen-9950x3d/"
        add("J6", "b", multicore("ryzen-8", path + "8-split"), ("alpaka", "Split 4 + 4"), ("alpaka", label),
            other=multicore("ryzen-8", path + suffix))
    add("J6", "b", multicore("gb10-20", "a2c70f1/gb10/20"), ("alpaka", "CPU number order"),
        ("alpaka", "X925 first"), other=multicore("gb10-20", "a2c70f1/gb10/20-x925-first"))

    for t in trials("results/route-c/choices.tsv"):
        if t.target == "ada":
            add("L7", "c", t, ("always-block", "Block per pair"), ("route-c", "Warp or block"), bundle=True,
                note="Changes both tile shape and work assignment.")
            add("L7", "c", t, ("128-cutoff", "128 B cutoff"), ("route-c", "256 B cutoff"))
            add("U7", "c", t, ("8x1", "8 × 1"), ("route-c", "6 × 1"))
            add("U8", "c", t, ("always-spill-capable", "General path"), ("route-c", "Single-panel path"),
                note="No pair needs a scratch row on either input.")
        else:
            add("J5", "c", t, ("fixed-stride", "Fixed stride"), ("route-c", "Dynamic batches"))
            add("L6", "c", t, ("pairs-only", "One pair per lane"), ("route-c", "Adaptive"))
            add("L6", "c", t, ("always-four", "Always four pairs"), ("route-c", "Adaptive"))
            add("L6", "c", t, ("unbounded-mix", "No size guard"), ("route-c", "3× size guard"))
            add("U7", "c", t, ("4x4", "4 × 4"), ("route-c", "8 × 4"))
    return probes


def render():
    # Keep one line per comparison so that a change in a run is easy to review.
    def encode(value):
        return json.dumps(value, ensure_ascii=False, allow_nan=False)

    protocols = []
    for mode, path in MATCHED.items():
        rows = ",\n".join(f'      "{key}": {encode(row)}' for key, row in matched(path).items())
        protocols.append(f'    "{mode}": {{\n' + rows + '\n    }')
    sections = []
    for key, rows in sorted(comparisons().items()):
        records = ",\n".join("      " + encode(row) for row in rows)
        sections.append(f'    "{key}": [\n{records}\n    ]')
    return ('{\n  "sources": ' + encode(MATCHED) + ',\n  "variants": ' + encode(VARIANTS)
            + ',\n  "runs": {\n' + ',\n'.join(protocols) + '\n  },\n  "probes": {\n' + ",\n".join(sections) + '\n  }\n}\n')


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Fail if the published dataset is stale.")
    args = parser.parse_args()
    data = render()
    if args.check:
        if not OUTPUT.is_file() or OUTPUT.read_text() != data:
            parser.error("Stale map data. Run python3 bench/map_data.py")
    else:
        OUTPUT.parent.mkdir(parents=True, exist_ok=True)
        OUTPUT.write_text(data)
