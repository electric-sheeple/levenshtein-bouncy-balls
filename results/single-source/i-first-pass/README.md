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
