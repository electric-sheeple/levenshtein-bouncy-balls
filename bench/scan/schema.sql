-- Configuration IDs identify requested settings, not binaries. Observations
-- reference a specific build. A scope, process or input change breaks a pair.
-- Source list, not the driver's random-letters transform. Legacy studies
-- supply different subsets of the optional columns.
CREATE TABLE inputs (
    input text NOT NULL UNIQUE, sha256 text NOT NULL, words integer NOT NULL CHECK (words >= 2),
    over64 integer NOT NULL CHECK (over64 BETWEEN 0 AND words),
    total_bytes bigint, runs integer, uniform_short integer, pairs integer,
    min_bytes integer, max_bytes integer, equal_stride32 integer, score_sum bigint,
    PRIMARY KEY (input, sha256)
);
CREATE TABLE configs (
    config_id text PRIMARY KEY, backend text NOT NULL, entry text,
    lev_cpu_packs integer, lev_cpu_texts text, lev_cpu_sort_short text, lev_cpu_trim text,
    lev_gpu_order text, lev_gpu_pairing text, lev_gpu_short_unroll integer,
    lev_gpu_wave_unroll integer, lev_gpu_tail_unroll integer, lev_gpu_delay integer,
    lev_gpu_padding text, lev_hybrid_min_words integer
);
CREATE TABLE requests (
    request_id integer PRIMARY KEY, input text NOT NULL, input_sha256 text NOT NULL,
    scan text NOT NULL, backend text NOT NULL, requested text NOT NULL, workers integer,
    source_sha256 text NOT NULL, baseline_id text REFERENCES configs, config_id text REFERENCES configs,
    legality text NOT NULL, reason text, route text, inactive_axes text,
    processes integer NOT NULL, runs integer NOT NULL, trials integer NOT NULL,
    scope text NOT NULL, observation text NOT NULL,
    FOREIGN KEY (input,input_sha256) REFERENCES inputs
);
CREATE TABLE builds (
    backend text NOT NULL, batch integer NOT NULL, executable_sha256 text NOT NULL,
    source_sha256 text NOT NULL, config_id text NOT NULL REFERENCES configs, arch text NOT NULL,
    toolchain text NOT NULL, region text NOT NULL, code_bytes integer NOT NULL,
    code_sha256 text NOT NULL,
    PRIMARY KEY (backend, batch, executable_sha256, config_id)
);
CREATE TABLE series (
    series_id integer PRIMARY KEY, system text NOT NULL, backend text NOT NULL,
    batch integer NOT NULL, executable_sha256 text NOT NULL, compiler text NOT NULL,
    affinity text NOT NULL, input text NOT NULL, input_sha256 text NOT NULL,
    transform text NOT NULL CHECK (transform IN ('words','letters')),
    process integer NOT NULL CHECK (process > 0),
    entry_index integer NOT NULL CHECK (entry_index > 0), config_id text NOT NULL,
    control integer NOT NULL CHECK (control = CASE WHEN entry_index = 2 THEN 1 ELSE 0 END),
    scope text NOT NULL CHECK (scope = 'call'), throttles integer, status text NOT NULL,
    FOREIGN KEY (backend,batch,executable_sha256,config_id) REFERENCES builds,
    UNIQUE (system, backend, batch, executable_sha256, compiler, affinity, input,
            input_sha256, transform, process, entry_index)
);
CREATE TABLE samples (
    series_id integer NOT NULL REFERENCES series,
    round integer NOT NULL CHECK (round BETWEEN 1 AND 3),
    trial integer NOT NULL CHECK (trial BETWEEN 1 AND 51),
    us numeric NOT NULL CHECK (us > 0), PRIMARY KEY (series_id, round, trial)
);

-- Keep a round only if all 51 trials are present, then require all three rounds.
CREATE VIEW rounds AS
SELECT series_id, round, us AS round_us FROM (
    SELECT samples.*, row_number() OVER (PARTITION BY series_id, round ORDER BY us) AS trial_rank,
           count(*) OVER (PARTITION BY series_id, round) AS n
    FROM samples
) AS ranked WHERE n = 51 AND trial_rank = 26;

CREATE VIEW medians AS
SELECT s.*, r.round_us AS median_us, r.low_us, r.high_us,
       100.0 * (r.high_us - r.low_us) / r.round_us AS round_span_pct
FROM series s JOIN (
    SELECT rounds.*, row_number() OVER (PARTITION BY series_id ORDER BY round_us) AS round_rank,
           min(round_us) OVER (PARTITION BY series_id) AS low_us,
           max(round_us) OVER (PARTITION BY series_id) AS high_us,
           count(*) OVER (PARTITION BY series_id) AS n
    FROM rounds
) AS r USING (series_id) WHERE n = 3 AND round_rank = 2;

-- Entry 2 repeats entry 1's configuration. Negative change means faster.
CREATE VIEW effects AS
WITH paired AS MATERIALIZED (SELECT * FROM medians)
SELECT c.*, b.config_id AS baseline_id, b.series_id AS baseline_series_id,
       d.series_id AS duplicate_series_id, b.median_us AS baseline_us, d.median_us AS duplicate_us,
       b.round_span_pct AS baseline_span_pct, d.round_span_pct AS duplicate_span_pct,
       CASE WHEN c.high_us < b.low_us AND c.high_us < d.low_us THEN 'faster'
            WHEN c.low_us > b.high_us AND c.low_us > d.high_us THEN 'slower'
            ELSE 'overlap' END AS round_order,
       100.0 * (c.median_us - b.median_us) / b.median_us AS change_pct,
       100.0 * (d.median_us - b.median_us) / b.median_us AS duplicate_pct
FROM paired b
JOIN paired d USING (system, backend, batch, executable_sha256, compiler, affinity, input,
                      input_sha256, transform, process, scope, status, config_id)
JOIN paired c USING (system, backend, batch, executable_sha256, compiler, affinity, input,
                      input_sha256, transform, process, scope, status)
WHERE b.entry_index = 1 AND d.entry_index = 2 AND c.entry_index > 2;

-- A zero throttle count is not evidence that the system was quiet. Preserve
-- extrema and flag reversals instead of averaging across processes.
CREATE VIEW comparison_checks AS
SELECT system, backend, affinity, batch, executable_sha256, compiler,
       input, input_sha256, transform, scope, baseline_id, config_id,
       count(*) AS processes, sum(CASE WHEN status='noisy' THEN 1 ELSE 0 END) AS noisy,
       sum(CASE WHEN status='reserved' THEN 1 ELSE 0 END) AS reserved_processes,
       min(change_pct) AS min_change_pct, max(change_pct) AS max_change_pct,
       max(abs(duplicate_pct)) AS worst_duplicate_pct,
       max(baseline_span_pct) AS baseline_span_pct, max(duplicate_span_pct) AS duplicate_span_pct,
       max(round_span_pct) AS candidate_span_pct,
       CASE WHEN count(DISTINCT round_order) = 1 THEN min(round_order)
            ELSE 'inconsistent' END AS round_order
FROM effects
GROUP BY system, backend, affinity, batch, executable_sha256, compiler,
         input, input_sha256, transform, scope, baseline_id, config_id;

-- Reverse the denominator for the portability question: how much slower
-- is the common policy than each separately identified specialist?
CREATE VIEW specialist_gaps AS
SELECT system, backend, affinity, input, input_sha256, transform, process,
       batch, executable_sha256, status, entry, baseline_us AS common_us,
       median_us AS specialist_us, duplicate_pct,
       100.0 * (baseline_us - median_us) / median_us AS gap_pct
FROM effects JOIN configs USING (config_id, backend)
WHERE entry IS NOT NULL;
