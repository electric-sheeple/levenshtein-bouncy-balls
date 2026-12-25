-- Shared PostgreSQL / SQLite schema. Columns follow the TSV headers.
CREATE TABLE systems (
    system text PRIMARY KEY, cpu text NOT NULL, gpu text NOT NULL, sm integer NOT NULL,
    nvcc text NOT NULL, clang text NOT NULL, gcc text NOT NULL
);
CREATE TABLE inputs (
    input text PRIMARY KEY, words integer NOT NULL, pairs bigint NOT NULL,
    min_bytes integer NOT NULL, max_bytes integer NOT NULL, total_bytes bigint NOT NULL,
    over64 integer NOT NULL, runs integer NOT NULL, equal_stride32 integer NOT NULL,
    score_sum bigint NOT NULL, sha256 text NOT NULL
);
CREATE TABLE variants (
    variant text PRIMARY KEY, short_only_order text NOT NULL, mixed_short_order text NOT NULL,
    mixed_split text NOT NULL, lane_pairing text NOT NULL, short_unroll integer NOT NULL,
    wave_unroll integer NOT NULL, tail_unroll integer NOT NULL, outer_unroll text NOT NULL,
    upload_order text NOT NULL, source_sha256 text NOT NULL
);
CREATE TABLE builds (
    system text NOT NULL REFERENCES systems, backend text NOT NULL, variant text NOT NULL REFERENCES variants,
    code_bytes integer NOT NULL, code_sha256 text NOT NULL, registers integer, shared_bytes integer,
    PRIMARY KEY (system, backend, variant)
);

CREATE TABLE sweep (
    study text NOT NULL, system text NOT NULL REFERENCES systems, input text NOT NULL REFERENCES inputs,
    variant text NOT NULL REFERENCES variants, control integer NOT NULL CHECK (control IN (0,1)),
    trials integer NOT NULL, r1_us numeric NOT NULL, r2_us numeric NOT NULL, r3_us numeric NOT NULL,
    median_us numeric NOT NULL CHECK (median_us > 0),
    PRIMARY KEY (study, system, input, variant, control)
);
-- Stock runs recorded only medians, in separate processes before and after each sweep.
CREATE TABLE standard (
    study text NOT NULL, system text NOT NULL REFERENCES systems, input text NOT NULL REFERENCES inputs,
    variant text NOT NULL REFERENCES variants, control integer NOT NULL CHECK (control IN (0,1)),
    process integer NOT NULL, trials integer NOT NULL,
    r1_us numeric NOT NULL, r2_us numeric NOT NULL, r3_us numeric NOT NULL, median_us numeric NOT NULL,
    PRIMARY KEY (study, system, input, variant, control, process)
);

-- Avoid repeating five string keys on every sample. IDs are local to this data set.
CREATE TABLE series (
    series_id integer PRIMARY KEY, study text NOT NULL, system text NOT NULL, input text NOT NULL,
    variant text NOT NULL, control integer NOT NULL,
    UNIQUE (study, system, input, variant, control),
    FOREIGN KEY (study, system, input, variant, control) REFERENCES sweep
);
CREATE TABLE samples (
    series_id integer NOT NULL REFERENCES series, round integer NOT NULL CHECK (round BETWEEN 1 AND 3),
    trial integer NOT NULL CHECK (trial > 0), position integer NOT NULL CHECK (position > 0),
    us numeric NOT NULL CHECK (us > 0),
    PRIMARY KEY (series_id, round, trial)
);
CREATE VIEW calls AS
SELECT study, system, input, variant, control, round, trial, position, us
FROM samples JOIN series USING (series_id);

-- Only compare to the unreplicated baseline in the same timing batch.
CREATE VIEW speedups AS
SELECT s.*, b.median_us AS e8_us, 1.0 * b.median_us / s.median_us AS speedup
FROM sweep s JOIN sweep b USING (study, system, input)
WHERE b.variant = 'e8' AND b.control = 0;

CREATE VIEW choices AS
SELECT s.*, i.words, i.pairs, i.over64, i.equal_stride32, i.total_bytes, i.runs,
       v.short_only_order, v.mixed_short_order, v.mixed_split, v.lane_pairing,
       v.short_unroll, v.wave_unroll, v.tail_unroll, v.outer_unroll, v.upload_order,
       g.gpu, g.sm, g.nvcc, b.code_bytes, b.registers, b.shared_bytes
FROM speedups s JOIN inputs i USING (input) JOIN variants v USING (variant)
JOIN systems g USING (system) JOIN builds b USING (system, variant)
WHERE b.backend = 'cuda';

-- Only project policies expressible in the current solver. Do not silently
-- substitute another upload, partition or outer-loop strategy for a probe.
CREATE VIEW gpu_settings AS
SELECT variant,
       CASE WHEN short_only_order = 'length_desc' THEN 'length'
            WHEN mixed_short_order = 'length_desc' THEN 'short_only'
            ELSE 'reverse' END AS lev_gpu_order,
       CASE lane_pairing WHEN 'equal_stride32' THEN 'equal_stride'
            ELSE lane_pairing END AS lev_gpu_pairing,
       short_unroll AS lev_gpu_short_unroll, wave_unroll AS lev_gpu_wave_unroll,
       tail_unroll AS lev_gpu_tail_unroll,
       1 AS lev_gpu_delay, 'full' AS lev_gpu_padding
FROM variants
WHERE mixed_split IN ('length_sort', 'stable_partition')
  AND outer_unroll = 'auto' AND upload_order = 'traversal';
