#!/usr/bin/env python3
"""Write docs/results.md and the table of README.md from the result files in results/.

Usage: bench/tables.py <CPU result> <GPU result>, for example: bench/tables.py cpu-cortex-x925 gpu-gb10
The two arguments name the results of the animations, as for bench/races.py. The tables use every result file.
Requirements: Python 3.
"""

import argparse
from pathlib import Path

from entries import INPUTS, RACES, RUNS, machines, medians, read_times

ROOT = Path(__file__).resolve().parent.parent
BEGIN = "<!-- bench/tables.py writes the lines between this marker and the next one. -->"
END = "<!-- The lines of bench/tables.py end here. -->"


def number(us):
    return f"{us:,.1f}"


def fastest(entries, times, case="words"):
    """Return the smallest time of the entries and its entry. The control is the alpaka function and does not count."""
    return min((times[case, entry.name], entry) for entry in entries
               if entry.name != "alpaka-control" and (case, entry.name) in times)


def table(header, rows, align):
    lines = ["| " + " | ".join(header) + " |", "| " + " | ".join(align) + " |"]
    lines += ["| " + " | ".join(row) + " |" for row in rows]
    return lines


def load(results):
    """Return the described machines that have a result file, with their toolchains and times."""
    described = machines(results)
    files = {path.stem for path in results.glob("*.tsv")} - {"machines"}
    unknown = files - {machine.file for machine in described}
    if unknown:
        raise ValueError(f"results/machines.tsv does not describe {', '.join(sorted(unknown))}.")
    loaded = []
    for machine in described:
        if machine.file in files:
            toolchain, runs = read_times(results / f"{machine.file}.tsv")
            loaded.append((machine, toolchain, runs, medians(runs)))
    return loaded


def results_page(loaded):
    lines = [
        "# Results",
        "",
        "`bench/tables.py` writes this file from the files in `results/`.",
        "Each time is in µs for one list call on 72 words, which gives 2,556 distances.",
        "Each time is the median of three run medians. A run has 51 timed passes of each entry.",
        "The input `words` is the word list of bddicken/languages.",
        "The input `letters` keeps each length and replaces each byte with a random lowercase letter.",
        "The entry `alpaka control` times the alpaka function a second time.",
        "A dash marks an entry that the machine cannot build. [method.md](method.md) gives the conditions.",
        "Bold marks the smallest time in a column. The control does not count.",
        "",
        "## Machines",
        "",
    ]
    lines += table(["Result", "Machine", "Toolchain"],
                   [[f"`results/{m.file}.tsv`", m.description, toolchain] for m, toolchain, _, _ in loaded],
                   ["---", "---", "---"])
    lines += ["", "## First entry on each machine", ""]
    rows = []
    for machine, _, _, times in loaded:
        race = RACES[machine.race]
        for case in INPUTS:
            time, entry = fastest(race.entries, times, case)
            rows.append([race.title, machine.name, f"`{case}`", entry.label, number(time),
                         number(times[case, "alpaka"])])
    lines += table(["Race", "Machine", "Input", "First entry", "Time", "alpaka"], rows,
                   ["---", "---", "---", "---", "---:", "---:"])

    for key, race in RACES.items():
        columns = [item for item in loaded if item[0].race == key]
        if not columns:
            continue
        lines += ["", f"## {race.title}, {race.thread}"]
        for case in INPUTS:
            lines += ["", f"### `{case}`", ""]
            leaders = {m.file: fastest(race.entries, times, case)[1].name for m, _, _, times in columns}
            rows = []
            for entry in race.entries:
                cells = [f"[{entry.label}]({entry.source})"]
                for machine, _, _, times in columns:
                    time = times.get((case, entry.name))
                    cell = "—" if time is None else number(time)
                    cells.append(f"**{cell}**" if leaders[machine.file] == entry.name else cell)
                rows.append(cells)
            lines += table(["Entry"] + [m.name for m, _, _, _ in columns], rows,
                           ["---"] + ["---:"] * len(columns))

    lines += ["", "## Run medians", "", "Each cell is the median of the 51 timed passes of one run."]
    for machine, _, runs, _ in loaded:
        race = RACES[machine.race]
        lines += ["", f"### `results/{machine.file}.tsv`", ""]
        header = ["Entry"] + [f"`{case}` {run}" for case in INPUTS for run in RUNS]
        rows = [[entry.label] + [number(runs[case, entry.name, run]) for case in INPUTS for run in RUNS]
                for entry in race.entries if ("words", entry.name, 1) in runs]
        lines += table(header, rows, ["---"] + ["---:"] * (len(header) - 1))
    return "\n".join(lines) + "\n"


def readme_block(loaded, animated):
    rows = []
    for machine, _, _, times in loaded:
        race = RACES[machine.race]
        time, entry = fastest([entry for entry in race.entries if entry.name != "alpaka"], times)
        rows.append([f"{race.title}, {race.thread}", machine.name, f"{number(times['words', 'alpaka'])} µs",
                     f"{entry.label}, {number(time)} µs"])
    lines = table(["Race", "Machine", "alpaka", "Fastest other entry"], rows, ["---", "---", "---:", "---"])
    lines += [""]
    for machine in animated:
        lines.append(f"The {RACES[machine.race].title} animation shows `results/{machine.file}.tsv`: "
                     f"{machine.description}.")
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("cpu", help="the result of the CPU animation, for example cpu-cortex-x925")
    parser.add_argument("gpu", help="the result of the GPU animation, for example gpu-gb10")
    args = parser.parse_args()
    loaded = load(ROOT / "results")
    present = {machine.file: machine for machine, _, _, _ in loaded}
    animated = []
    for key, file in (("cpu", args.cpu), ("gpu", args.gpu)):
        if file not in present or present[file].race != key:
            parser.error(f"results/ has no {key.upper()} result {file} that results/machines.tsv describes.")
        animated.append(present[file])

    (ROOT / "docs" / "results.md").write_text(results_page(loaded))
    readme = ROOT / "README.md"
    text = readme.read_text()
    head, rest = text.split(BEGIN + "\n", 1)
    _, tail = rest.split(END, 1)
    readme.write_text(head + BEGIN + "\n" + "\n".join(readme_block(loaded, animated)) + "\n" + END + tail)
    print("Wrote docs/results.md and the table of README.md.")


if __name__ == "__main__":
    main()
