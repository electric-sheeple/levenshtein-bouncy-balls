"""The entries of the races and the machines of the result files.

bench/races.py and bench/tables.py read the entries from here. results/machines.tsv describes the machines.
"""

import csv
from pathlib import Path
import statistics
from typing import NamedTuple


class Entry(NamedTuple):
    name: str  # The name in the output of the driver.
    label: str  # The name in the animations and the tables.
    mark: str  # An icon of bench/icons.sh, or the text of a drawn chip.
    color: str
    source: str  # The source at its pinned revision. A relative path names a file of this repository.
    option: str = ""  # An option that this build adds to the command of the benchmark, in the two-row race.

    @property
    def title(self):
        """The name in the tables. A build with an option is a second build of the entry with the same label."""
        return f"{self.label}, `{self.option}`" if self.option else self.label


MICROSECONDS = {"µs": 1, "ms": 1000}


class Race(NamedTuple):
    title: str
    thread: str  # The parallel resources of each entry.
    slowdown: int  # The animation shows the time of one list multiplied by this factor.
    entries: tuple
    inputs: tuple = ("words", "letters")  # The inputs of the driver.
    statistic: str = "median_us"  # The column of a result file with the time of one run.
    unit: str = "µs"  # The unit of the tables.
    rules: str = ""  # A line of the animation for a race with rules of its own.

    def time(self, us):
        """A time in the unit of the race."""
        return f"{us / MICROSECONDS[self.unit]:,.1f}"


GITHUB = "https://github.com"
GIST = "https://gist.github.com"
ELIANCODE = f"{GITHUB}/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src"
STRINGZILLA = f"{GITHUB}/ashvardanian/StringZilla/{{}}/71e4ca7a5c6bd88504654bb17799cd408674cccb/include/stringzilla"
LANGUAGES = f"{GITHUB}/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein"
ALPAKA = Entry("alpaka", "alpaka", "alpaka", "00A688", "../levenshtein.cpp")
CONTROL = Entry("alpaka-control", "alpaka control", "alpaka", "00A688", "../levenshtein.cpp")

RACES = {
    "cpu": Race("CPU race", "1 thread", 2000, (
        ALPAKA, CONTROL,
        Entry("bitemyapp", "bitemyapp", "rust", "E4492D",
              f"{GITHUB}/bitemyapp/fast-levenshtein/tree/28cfc1ea3b31ac939de82478198a16d855f65a53"),
        Entry("eliancode", "eliancode", "ASM", "E6007D", f"{ELIANCODE}/lev_cpu.cpp"),
        Entry("can1357", "can1357", "cplusplus", "0073C4",
              f"{GIST}/can1357/e3ed79b1e56221e1588f693117c8c3c9/e0ee2081299ee3ba486e0239f078d4aa9ae0a866"),
        Entry("juliascript", "JuliaScript", "llvm", "0095D0",
              f"{GIST}/julia-script/8b600f17e5d745cd982b7a8b9b596b25/54e6019929822779cf7dceed67efa25c21069a57"),
        Entry("nekrolm", "Nekrolm", "rust", "4F251D",
              f"{GIST}/Nekrolm/1186cc82c8dadb43bfa54c796246dc61/cd6464e507aea87868cfe41e56b9833ee7398917"),
        Entry("stringzilla", "StringZilla", "c", "8551DB", STRINGZILLA.format("tree") + "/levenshtein"),
        Entry("rapidfuzz", "RapidFuzz", "cplusplus", "EE9126",
              f"{GITHUB}/rapidfuzz/rapidfuzz-cpp/tree/a8127f1acfd8815b0c8f618bfbd35bacbb1ed9ae"),
        Entry("edlib", "Edlib", "cplusplus", "5962DB",
              f"{GITHUB}/Martinsos/edlib/tree/ec2310eda1841ab48c14cd3d866778a4f5eb1491"),
    )),
    "multicore": Race("Multicore CPU race", "16 threads", 20000, (
        ALPAKA._replace(source="../experiments/multicore.cpp"), CONTROL._replace(source="../experiments/multicore.cpp"),
        Entry("eliancode", "eliancode", "ASM", "E6007D", f"{ELIANCODE}/lev_cpu.cpp"),
        Entry("patterns", "alpaka patterns", "alpaka", "0073C4", "../experiments/forms/patterns_across_lanes.cpp"),
    )),
    "gpu": Race("GPU race", "1 GPU", 4000, (
        ALPAKA, CONTROL,
        Entry("sandsnip3r", "SandSnip3r", "GPU", "036ECB",
              f"{GIST}/SandSnip3r/e2f3ba0a808623b376e4752d95f570af/948186dbcb12ef287ee56af678b3cc6cd3ad4813"),
        Entry("stringzilla-warp", "StringZilla warp", "GPU", "8551DB", STRINGZILLA.format("blob") + "/levenshtein/simt.cuh"),
        Entry("seqblaze", "SeqBlaze", "GPU", "009CB0",
              f"{GITHUB}/astding/seqblaze/blob/9da79632109bf28d515e9849141d25cbd3516cb6"
              "/crates/seqblaze-cuda/kernels/levenshtein.cuh"),
        Entry("karims", "karims", "GPU", "2C9B42",
              f"{GITHUB}/karims/editdist-bench/blob/a785d0744539d4f7227a158a2602ae84fdb9b7bd/csrc/gpu_myers.cuh"),
        Entry("eliancode-packed", "eliancode packed", "GPU", "C43140", f"{ELIANCODE}/lev_gpu.cu"),
        Entry("eliancode-striped", "eliancode striped", "GPU", "E6007D", f"{ELIANCODE}/lev_gpu_shortcuts.cu"),
        Entry("jacobgeisen", "jacobgeisen", "GPU", "EE6729",
              f"{GITHUB}/jacobgeisen/cuda-edit-distance-wavefront/blob/03399dd0c8efac01a8348c159c4136e6aaafbb69"
              "/competing_baselines.cu"),
    )),
    "rows": Race("Original benchmark rules", "1 thread", 20, (
        Entry("alpaka", "C++ with alpaka", "alpaka", "00A688", "../experiments/bddicken-rules/two_rows.cpp"),
        Entry("rust", "Rust", "rust", "E4492D", f"{LANGUAGES}/rust/src/levenshtein.rs"),
        Entry("rust-native", "Rust", "rust", "E4492D", f"{LANGUAGES}/rust/src/levenshtein.rs",
              "-C target-cpu=native"),
        Entry("zig", "Zig", "zig", "F7A41D", f"{LANGUAGES}/zig/levenshtein.zig"),
        Entry("fortran", "Fortran", "fortran", "7843AC", f"{LANGUAGES}/fortran/levenshtein.f90"),
        Entry("fortran-native", "Fortran", "fortran", "7843AC", f"{LANGUAGES}/fortran/levenshtein.f90",
              "-march=native"),
        Entry("cpp", "C++", "cplusplus", "006EBE", f"{LANGUAGES}/cpp/run.cpp"),
        Entry("c", "C", "c", "659AD2", f"{LANGUAGES}/c/levenshtein.c"),
        Entry("c-native", "C", "c", "659AD2", f"{LANGUAGES}/c/levenshtein.c", "-march=native"),
        Entry("java", "Java", "java", "B07219", f"{LANGUAGES}/jvm/levenshtein.java"),
        Entry("csharp", "C#", "csharp", "A733AD", f"{LANGUAGES}/csharp/in-process/code.cs"),
        Entry("python", "Python", "python", "F2B72C", f"{LANGUAGES}/py/levenshtein.py"),
    ), inputs=("words",), statistic="mean_us", unit="ms",
       rules="Wagner–Fischer with two rows, one pair at a time · the rules of bddicken/languages"),
}

# The sums of the distances of each input.
SUMS = {"words": 554324, "letters": 544808}
RUNS = (1, 2, 3)


class Machine(NamedTuple):
    file: str  # The name of the result file without the suffix. The prefix names the race.
    name: str  # A short name for the animations and the table headers.
    description: str

    @property
    def race(self):
        return self.file.split("/", 1)[0].split("-", 1)[0]


def machines(results):
    """The machines in results/machines.tsv, in the order of that file."""
    with (results / "machines.tsv").open(newline="") as table:
        return [Machine(**row) for row in csv.DictReader(table, delimiter="\t")]


def read_times(source, race):
    """Read one result file of a race. Return the toolchain and {(input, entry, run): time of the run in µs}."""
    lines = Path(source).read_text().splitlines()
    runs = {}
    rows = (line for line in lines if not line.startswith("#"))
    for row in csv.DictReader(rows, delimiter="\t"):
        key = (row["input"], row["implementation"], int(row["run"]))
        time = float(row[race.statistic])
        if key in runs or key[0] not in race.inputs or key[2] not in RUNS or not time > 0:
            raise ValueError(f"Invalid timing for {key} in {source}")
        runs[key] = time
    for case in race.inputs:
        if f"# {case}: 72 words, sum {SUMS[case]}" not in lines:
            raise ValueError(f"{source} has no result for the input {case} of 72 words.")
    toolchain = [line.split(": ", 1)[1] for line in lines if line.startswith("# Toolchain: ")]
    if len(toolchain) != 1:
        raise ValueError(f"{source} does not state its toolchain once.")
    return toolchain[0], runs


def medians(runs):
    """Return {(input, entry): median of the runs}."""
    names = {(case, name) for case, name, _ in runs}
    return {key: statistics.median(runs[(*key, run)] for run in RUNS) for key in names}
