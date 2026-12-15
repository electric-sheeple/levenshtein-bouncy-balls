#!/usr/bin/env python3
"""Write docs/results.md and the table of README.md from the result files in results/.

Usage: bench/tables.py <result>..., for example: bench/tables.py cpu-cortex-x925 gpu-gb10 rows-cortex-x925
The arguments name the results of the animations, as for bench/races.py. The tables use every result file.
Requirements: Python 3.
"""

import argparse
from pathlib import Path

from entries import RACES, RUNS, machines, medians, read_times

ROOT = Path(__file__).resolve().parent.parent
BEGIN = "<!-- bench/tables.py writes the lines between this marker and the next one. -->"
END = "<!-- The lines of bench/tables.py end here. -->"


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
        if (results / f"{machine.file}.tsv").is_file():
            toolchain, runs = read_times(results / f"{machine.file}.tsv", RACES[machine.race])
            loaded.append((machine, toolchain, runs, medians(runs)))
    return loaded


def results_page(loaded):
    lines = [
        "# Results",
        "",
        "`bench/tables.py` writes this file from the files in `results/`.",
        "Each time is for one list call on 72 words, which gives 2,556 distances.",
        "The input `words` is the word list of bddicken/languages.",
        "The input `letters` keeps each length and replaces each byte with a random lowercase letter.",
        "A dash marks an entry that the build of the machine leaves out.",
        "Bold marks the smallest time in a column. The control does not count.",
        "",
        "- CPU and GPU races: times in µs. See [method.md](method.md) and [multicore.md](multicore.md).",
        "  Each time is the median of three run medians. A run has 51 timed passes of each entry.",
        "  The entry `alpaka control` times the alpaka function a second time.",
        "- Two-row race: times in ms. [two_rows.md](two_rows.md) gives the conditions.",
        "  Each time is the median of three runs. A run gives the mean time of the list calls in 10 s.",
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
        for case in race.inputs:
            time, entry = fastest(race.entries, times, case)
            rows.append([race.title, machine.name, f"`{case}`", entry.title, f"{race.time(time)} {race.unit}",
                         f"{race.time(times[case, 'alpaka'])} {race.unit}"])
    lines += table(["Race", "Machine", "Input", "First entry", "Time", "alpaka"], rows,
                   ["---", "---", "---", "---", "---:", "---:"])

    for key, race in RACES.items():
        columns = [item for item in loaded if item[0].race == key]
        if not columns:
            continue
        lines += ["", f"## {race.title}, {race.thread}, times in {race.unit}"]
        for case in race.inputs:
            lines += ["", f"### `{case}`", ""]
            leaders = {m.file: fastest(race.entries, times, case)[1].name for m, _, _, times in columns}
            rows = []
            for entry in race.entries:
                cells = [f"[{entry.title}]({entry.source})"]
                for machine, _, _, times in columns:
                    time = times.get((case, entry.name))
                    cell = "—" if time is None else race.time(time)
                    cells.append(f"**{cell}**" if leaders[machine.file] == entry.name else cell)
                rows.append(cells)
            lines += table(["Entry"] + [m.name for m, _, _, _ in columns], rows,
                           ["---"] + ["---:"] * len(columns))

    lines += ["", "## Runs", "", "Each cell is the time of one run, in the unit of its race."]
    for machine, _, runs, _ in loaded:
        race = RACES[machine.race]
        lines += ["", f"### `results/{machine.file}.tsv`", ""]
        header = ["Entry"] + [f"`{case}` {run}" for case in race.inputs for run in RUNS]
        rows = [[entry.title] + [race.time(runs[case, entry.name, run]) for case in race.inputs for run in RUNS]
                for entry in race.entries if ("words", entry.name, 1) in runs]
        lines += table(header, rows, ["---"] + ["---:"] * (len(header) - 1))
    return "\n".join(lines) + "\n"


def readme_block(loaded, animated):
    rows = []
    for machine, _, _, times in loaded:
        race = RACES[machine.race]
        time, entry = fastest([entry for entry in race.entries if entry.name != "alpaka"], times)
        rows.append([f"{race.title}, {race.thread}", machine.name,
                     f"{race.time(times['words', 'alpaka'])} {race.unit}",
                     f"{entry.title}, {race.time(time)} {race.unit}"])
    lines = table(["Race", "Machine", "alpaka", "Fastest other entry"], rows, ["---", "---", "---:", "---"])
    lines += [""]
    for machine in animated:
        lines.append(f"- {RACES[machine.race].title} animation: `results/{machine.file}.tsv`. {machine.description}.")
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("results", nargs="+", help="the result of an animation, for example cpu-cortex-x925")
    args = parser.parse_args()
    loaded = load(ROOT / "results")
    present = {machine.file: machine for machine, _, _, _ in loaded}
    for file in args.results:
        if file not in present:
            parser.error(f"results/ has no result {file} that results/machines.tsv describes.")
    animated = [present[file] for file in args.results]

    (ROOT / "docs" / "results.md").write_text(results_page(loaded))
    readme = ROOT / "README.md"
    text = readme.read_text()
    head, rest = text.split(BEGIN + "\n", 1)
    _, tail = rest.split(END, 1)
    readme.write_text(head + BEGIN + "\n" + "\n".join(readme_block(loaded, animated)) + "\n" + END + tail)
    print("Wrote docs/results.md and the table of README.md.")


if __name__ == "__main__":
    main()
