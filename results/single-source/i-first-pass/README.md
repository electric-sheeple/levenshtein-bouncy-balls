# Does an apparent GPU tuning win follow the setting?

**Diagnostic only.** At delay 2 the `full` and `wide` policies have
identical gaps, leading guard and kernel fingerprints. But the
[layout scan](../i-training/) on TITAN showed about 6% between them
on both 1,024-word lists. The usual control repeats the **same function**,
including retained buffers. The two policies are **separate entries**.

| Study | Entries 5 / 7 | First list pass, 5th / 7th calls | Measured order |
|---|---|---|---|
| [layout](../i-training/layout/) | full / wide | full / wide | stock |
| [swap](swap.tsv) | wide / full | wide / full | stock, entries exchanged |
| [normal](normal.tsv) | full / wide | full / wide | stock |
| [swapped](swapped.tsv) | full / wide | wide / full | stock |
| [repeat](repeat.tsv) | full / wide | full / wide | original layout binary reused |

First, swap just those settings in the manifest on all three GPUs.
This changes the comparison executable too. Then isolate the **first
untimed pass on the supplied list**, using a single additional binary
on TITAN. [Patch](first.patch) only a scratch copy of the comparison
driver. Boundary checks have already used the entries. Restore their
order before the clock warmup, all trials and randomized letters.
The fixed-length letters pass reuses buffers; it isn't a new allocation
experiment. These runs are sequential, not interleaved by mode.

Recreate the [training inputs](../i-training/) and use the recorded
`inputs.tsv` order, three processes and the [scan runner](../../../bench/scan/).
Use the stock driver for `swap`. For the two TITAN probes, apply
`patch -p1 < results/single-source/i-first-pass/first.patch` to a clean
scratch checkout, build once with `normal`, then use that same `--built`
directory with `LEV_SWAP_FIRST` **unset** for `normal` and set to **1** for
`swapped`. Both use the two original 1,024-word training seeds, in order.
Load each study separately. [controls.sql](controls.sql) compares the
copies within processes (set `search_path=scan` on PostgreSQL).

## The winner reversed in the original executable

TITAN, two independent 1,024-word lists, original words, seed 1 / 2.
Median of three **within-process** percentage changes in checked call time.
Negative means faster. Column 3 compares the equivalent entries; column 4
is a real choice, delay 1 → 2 with active gaps. The last row reuses
`--built` from the first, with just the two 1,024-word lists.

| In time order | Executable SHA-256 prefix | Wide vs full, delay 2 | Delay 2 vs 1, active |
|---|---|---:|---:|
| layout | aed42e10cd85 | +6.34 / +6.57% | **+5.75 / +7.61%** |
| swap | 9a5e691d689b | −0.02 / +1.08% | −3.79 / −4.24% |
| normal | 4134c2e05476 | +0.14 / −0.36% | −3.78 / −3.33% |
| swapped | 4134c2e05476 | −3.23 / −1.68% | −3.59 / −3.82% |
| repeat | aed42e10cd85 | −0.57 / −1.02% | **−3.76 / −3.83%** |

**Unresolved, not a tuning recommendation.** Delay 1 beat delay 2
with non-overlapping round ranges in all six original processes; delay 2
beat delay 1 in all six repeats, also on the letters transform. Worst
same-function duplicate difference across the table including letters:
1.17%. The first gap did not simply follow the entry or its position.
The equivalent-copy medians stayed within 1% on Ada and GB10 on these
lists in both stock builds.

Switching just the first two relevant calls in the probe coincided with
a smaller gap that persisted into letters. Each solver copy can retain
its own upload and result buffers. The first 1,024-word pass can grow
these after the boundary checks. But blocks of runs happened at different
times. We have **not** pinned this on allocation, code generation or any
particular device mechanism. On short lists there are no long-word waves.

For a final decision, retain both kinds of duplicates, counterbalance
first-use order independently of trial order, and revisit the **same**
binary in separate time windows. Keep the study ID: even identical
executable, input, affinity and process numbers can refer to different
sessions. Do not rank the probe driver with the production calls.
