#!/usr/bin/env python3
"""Render the animation of a race from one result file: media/<race>-race, as MP4 and as GIF.

Usage: bench/races.py <result>..., for example: bench/races.py cpu-cortex-x925 gpu-gb10 rows-cortex-x925
A result is the name of a file in results/ without the suffix .tsv. results/machines.tsv describes its machine.
The prefix of the name selects the race: cpu, multicore, gpu or rows.
Requirements: Python 3, Pycairo, FFmpeg with libx264, and the marks and fonts of bench/icons.sh in build/icons.
"""

import argparse
import os
from pathlib import Path

import cairo

from bounce import LABEL_END, MARGIN, WIDTH, animate, badge, box, encode, label, rgb, width
from entries import RACES, machines, medians, read_times

ROOT = Path(__file__).resolve().parent.parent


def duration(us):
    if us >= 1e6:
        return f"{us / 1e6:.2f} s"
    return f"{us / 1000:.2f} ms" if us >= 1000 else f"{us:.1f} µs"


def standings(race, source):
    """The entries in order of their time on the benchmark words. The control is the same function as alpaka.

    Two builds of one entry have the same label. The animation shows the faster build.
    """
    _, runs = read_times(source, race)
    times = medians(runs)
    unknown = {name for _, name in times} - {entry.name for entry in race.entries}
    if unknown:
        raise ValueError(f"{source} has entries of another race: {', '.join(sorted(unknown))}")
    fastest = {}
    for time, entry in sorted((times["words", entry.name], entry) for entry in race.entries
                              if entry.name != "alpaka-control" and ("words", entry.name) in times):
        fastest.setdefault(entry.label, (time, entry))
    return list(fastest.values())


def board(rows, race, machine, icons):
    """Draw everything except the balls. Return the board and the track of each ball."""
    pitch, top = 72, 144
    bottom = top + pitch * len(rows) + 32
    footer = [(f"{machine.name} · {race.thread}", 27, "333333"),
              (f"One crossing: 2,556 pairs of 72 words · {race.slowdown:,}× slow motion", 24, "555555")]
    if race.rules:
        footer.insert(1, (race.rules, 24, "555555"))
    base = cairo.ImageSurface(cairo.FORMAT_RGB24, WIDTH, bottom + 32 + 40 * len(footer))
    ctx = cairo.Context(base)
    box(ctx, 0, 0, WIDTH, base.get_height(), "FAFAFA")
    label(ctx, WIDTH / 2, 95, "Levenshtein Distance", 65, "121212", bold=True, align=.5)
    box(ctx, MARGIN, top, WIDTH - 2 * MARGIN, bottom - top, "EBEBEB")

    balls = []
    for rank, (us, entry) in enumerate(rows):
        y = top + 16 + (rank + .5) * pitch
        leader = rank < 4
        badge(ctx, 87, y, entry.mark, entry.color, icons)
        box(ctx, 130, y - 32, LABEL_END - 130, 64, "39393C")
        if leader:
            ctx.set_source_rgb(*(v * .21 for v in rgb(entry.color)))
            ctx.rectangle(130, y - 32, LABEL_END - 130, 64)
            ctx.fill()
            box(ctx, 130, y - 32, 7, 64, entry.color)
        time = duration(us)
        # A long name gets a smaller font, so that the name and the time fit in the label.
        room = LABEL_END - 12 - width(ctx, time, 28, bold=leader) - 146 - 18
        size = 28
        while width(ctx, entry.label, size, bold=True) > room:
            size -= 1
        label(ctx, 146, y + 9, entry.label, size, "FFFFFF", bold=True)
        label(ctx, LABEL_END - 12, y + 9, time, 28, "FFFFFF", bold=leader, align=1)
        balls.append((y, us * race.slowdown * 1e-6, rgb(entry.color)))

    for line, (text, size, fill) in enumerate(footer):
        label(ctx, WIDTH / 2, bottom + 45 + 40 * line, text, size, fill, align=.5)
    return base, balls


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("results", nargs="+", help="the result of a race, for example cpu-cortex-x925")
    parser.add_argument("--icons", type=Path, default=ROOT / "build" / "icons")
    args = parser.parse_args()
    # Fontconfig reads this file at the first use of a font. It adds the fonts of bench/icons.sh.
    os.environ["FONTCONFIG_FILE"] = str((args.icons / "fonts.conf").resolve(strict=True))
    results, media, build = ROOT / "results", ROOT / "media", ROOT / "build"
    build.mkdir(exist_ok=True)
    described = {machine.file: machine for machine in machines(results)}
    for file in args.results:
        machine = described.get(file)
        if machine is None or machine.race not in RACES:
            parser.error(f"results/machines.tsv describes no machine of a race with the result {file}.")
        key, race = machine.race, RACES[machine.race]
        base, balls = board(standings(race, results / f"{file}.tsv"), race, machine, args.icons)
        video = media / f"{key}-race.mp4"
        encode(video, base, balls)
        animate(video, media / f"{key}-race.gif", build / f"{key}-palette.png")
        print(f"Wrote {video} and its GIF from results/{file}.tsv.")


if __name__ == "__main__":
    main()
