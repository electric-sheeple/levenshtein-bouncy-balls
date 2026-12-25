-- E11, one row per system, input, plan and control flag in series.
CREATE TABLE systems (
    system text PRIMARY KEY, gpu text NOT NULL, sm integer NOT NULL,
    nvcc text NOT NULL, gcc text NOT NULL, host_core integer NOT NULL, timing_class text NOT NULL
);
CREATE TABLE devices (
    system text PRIMARY KEY REFERENCES systems,
    sms integer NOT NULL, max_blocks_per_sm integer NOT NULL
);
CREATE TABLE plans (
    plan text PRIMARY KEY, delay integer NOT NULL, padding text NOT NULL,
    guard_bytes integer NOT NULL, kernel text NOT NULL
);
CREATE TABLE inputs (
    input text PRIMARY KEY, workload text NOT NULL, mode text NOT NULL,
    words integer NOT NULL, long_words integer NOT NULL, uniform_short integer NOT NULL,
    longest integer NOT NULL, short_length integer, total_bytes integer NOT NULL,
    long_steady integer NOT NULL, long_tail integer NOT NULL, long_drain integer NOT NULL,
    cross_steady integer NOT NULL, cross_tail integer NOT NULL, cross_drain integer NOT NULL,
    score_sum bigint NOT NULL, sha256 text NOT NULL,
    UNIQUE (workload, mode), CHECK (mode IN ('full','omit_cross','force_wave'))
);
CREATE TABLE series (
    series_id integer PRIMARY KEY, system text NOT NULL REFERENCES systems,
    input text NOT NULL REFERENCES inputs, plan text NOT NULL REFERENCES plans,
    control integer NOT NULL CHECK (control IN (0,1)),
    call_us numeric, prepare_us numeric NOT NULL, stream_us numeric NOT NULL,
    UNIQUE (system, input, plan, control)
);
CREATE TABLE calls (
    series_id integer NOT NULL REFERENCES series, round integer NOT NULL,
    trial integer NOT NULL, position integer NOT NULL, us numeric NOT NULL,
    PRIMARY KEY (series_id, round, trial)
);
CREATE TABLE events (
    series_id integer NOT NULL REFERENCES series, round integer NOT NULL,
    trial integer NOT NULL, position integer NOT NULL,
    prepare_us numeric NOT NULL, stream_us numeric NOT NULL,
    PRIMARY KEY (series_id, round, trial)
);
-- Counts describe the submitted work, not cycles or serial contributions to latency.
CREATE VIEW choices AS
WITH grid AS (
    SELECT s.*, sys.timing_class, d.sms, p.delay, p.padding, p.kernel, p.guard_bytes,
           i.workload, i.mode, i.words, i.long_words, i.short_length, i.longest, i.total_bytes,
           i.long_words * (i.long_words - 1) / 2 AS long_blocks,
           CASE WHEN i.words > i.long_words THEN i.words - i.long_words - 1 ELSE 0 END AS strip_blocks,
           CASE WHEN i.mode = 'omit_cross' THEN 0
                ELSE i.long_words * (i.words - i.long_words) END AS cross_blocks,
           CASE WHEN i.mode = 'full' THEN i.long_words * i.uniform_short ELSE 0 END AS run_blocks,
           i.long_steady + i.long_tail + p.delay * i.long_drain AS long_ticks,
           i.cross_steady + i.cross_tail + p.delay * i.cross_drain AS cross_ticks,
           CASE WHEN p.padding IN ('full','wide') THEN p.guard_bytes WHEN i.long_words = 0 THEN 1
                ELSE ((i.longest - 1) / 32) * p.delay END AS gap_bytes
    FROM series s JOIN inputs i USING (input) JOIN plans p USING (plan)
    JOIN systems sys USING (system) JOIN devices d USING (system)
)
SELECT grid.*, 1.0 * long_blocks / sms AS long_blocks_per_sm,
       long_blocks + strip_blocks + cross_blocks AS blocks,
       cross_blocks - run_blocks AS cross_waves,
       total_bytes + guard_bytes + words * (16 + gap_bytes) AS upload_bytes
FROM grid;

CREATE VIEW effects AS
SELECT a.system, a.timing_class, a.input, a.workload, a.mode,
       a.plan AS baseline, b.plan AS candidate,
       CASE WHEN a.kernel = b.kernel THEN 'layout'
            WHEN a.plan = 'wide' AND a.long_ticks + a.cross_ticks = 0 THEN 'compiler_quirk'
            ELSE 'mixed' END AS effect_class,
       a.kernel = b.kernel AS same_kernel,
       a.guard_bytes = b.guard_bytes AND a.gap_bytes = b.gap_bytes AS same_layout,
       a.series_id AS baseline_id, b.series_id AS candidate_id,
       a.call_us AS baseline_call_us, b.call_us AS candidate_call_us,
       a.stream_us AS baseline_stream_us, b.stream_us AS candidate_stream_us,
       1.0 * a.call_us / b.call_us AS call_speedup,
       1.0 * a.stream_us / b.stream_us AS stream_speedup
FROM choices a JOIN choices b ON a.system = b.system AND a.input = b.input
WHERE a.control = 0 AND b.control = 0 AND
      ((a.plan = 'e9' AND b.plan IN ('tight','wide','e10'))
       OR (a.plan = 'wide' AND b.plan = 'd2') OR (a.plan = 'd2' AND b.plan = 'e10'));

-- Separate event-only sweeps: prefixes of the exact same 72 by 750-byte input.
CREATE TABLE grid (
    system text NOT NULL REFERENCES devices, sweep text NOT NULL,
    blocks integer NOT NULL CHECK (blocks BETWEEN 1 AND 2556),
    plan text NOT NULL REFERENCES plans, control integer NOT NULL CHECK (control IN (0,1)),
    round integer NOT NULL CHECK (round BETWEEN 1 AND 3), trial integer NOT NULL CHECK (trial BETWEEN 1 AND 21),
    position integer NOT NULL, prepare_us numeric NOT NULL, stream_us numeric NOT NULL,
    PRIMARY KEY (system, sweep, blocks, plan, control, round, trial)
);
CREATE VIEW grid_summary AS
WITH trials AS (
    SELECT *, row_number() OVER (PARTITION BY system, sweep, blocks, plan, control, round
                                 ORDER BY stream_us) AS trial_rank FROM grid
), rounds AS (
    SELECT *, row_number() OVER (PARTITION BY system, sweep, blocks, plan, control
                                 ORDER BY stream_us) AS round_rank FROM trials WHERE trial_rank = 11
)
SELECT system, timing_class, sweep, 'w750s32l72' AS input, blocks, sms, max_blocks_per_sm,
       1.0 * blocks / sms AS blocks_per_sm,
       max(CASE WHEN plan = 'wide' AND control = 0 THEN stream_us END) AS wide_us,
       max(CASE WHEN plan = 'wide' AND control = 1 THEN stream_us END) AS control_us,
       max(CASE WHEN plan = 'd2' THEN stream_us END) AS d2_us
FROM rounds JOIN devices USING (system) JOIN systems USING (system) WHERE round_rank = 2
GROUP BY system, timing_class, sweep, blocks, sms, max_blocks_per_sm;
