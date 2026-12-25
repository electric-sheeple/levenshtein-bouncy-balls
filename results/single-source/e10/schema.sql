-- E10 CUDA observations; column order follows each TSV.
CREATE TABLE systems (
    system text PRIMARY KEY, gpu text NOT NULL, sm integer NOT NULL,
    nvcc text NOT NULL, gcc text NOT NULL, host_core integer NOT NULL,
    timing_class text NOT NULL CHECK (timing_class IN ('reserved', 'exploratory'))
);
CREATE TABLE inputs (
    input text PRIMARY KEY, words integer NOT NULL, over64 integer NOT NULL,
    total_bytes bigint NOT NULL, score_sum bigint NOT NULL, sha256 text NOT NULL
);
CREATE TABLE plans (
    study text NOT NULL, plan text NOT NULL, short_order text NOT NULL,
    pairing text NOT NULL, short_unroll integer NOT NULL, wave_unroll integer NOT NULL,
    tail_unroll integer NOT NULL, delay integer NOT NULL, padding text NOT NULL,
    binding text NOT NULL, PRIMARY KEY (study, plan)
);
CREATE TABLE builds (
    system text NOT NULL REFERENCES systems, study text NOT NULL, plan text NOT NULL,
    code_bytes integer NOT NULL, code_sha256 text NOT NULL, loop_offset_bytes integer NOT NULL,
    loop_instructions integer NOT NULL, loop_opcodes_sha256 text NOT NULL, loop_sha256 text NOT NULL,
    registers integer NOT NULL, shared_bytes integer NOT NULL,
    PRIMARY KEY (system, study, plan), FOREIGN KEY (study, plan) REFERENCES plans
);
-- Compile-only controls. "system" identifies the input PTX, not a timing run.
CREATE TABLE assembly (
    system text NOT NULL, study text NOT NULL, plan text NOT NULL, ptxas text NOT NULL,
    ptx_sha256 text NOT NULL, ptx_loop_instructions integer NOT NULL, ptx_loop_normalized_sha256 text NOT NULL,
    code_bytes integer NOT NULL, code_sha256 text NOT NULL, loop_offset_bytes integer NOT NULL,
    loop_instructions integer NOT NULL, loop_opcodes_sha256 text NOT NULL, loop_sha256 text NOT NULL,
    registers integer NOT NULL, shared_bytes integer NOT NULL,
    PRIMARY KEY (system, study, plan, ptxas), FOREIGN KEY (system, study, plan) REFERENCES builds
);
CREATE TABLE contrasts (
    study text NOT NULL, input text NOT NULL REFERENCES inputs,
    baseline text NOT NULL, candidate text NOT NULL, axis text NOT NULL,
    effect_class text NOT NULL CHECK (effect_class IN
        ('compiler_quirk', 'inactive_control', 'algorithm', 'layout', 'mixed')),
    PRIMARY KEY (study, input, baseline, candidate),
    FOREIGN KEY (study, baseline) REFERENCES plans, FOREIGN KEY (study, candidate) REFERENCES plans
);
CREATE TABLE series (
    series_id integer PRIMARY KEY, system text NOT NULL, study text NOT NULL,
    input text NOT NULL REFERENCES inputs, plan text NOT NULL,
    control integer NOT NULL CHECK (control IN (0,1)),
    call_us numeric NOT NULL, prepare_us numeric, stream_us numeric,
    UNIQUE (system, study, input, plan, control),
    FOREIGN KEY (system, study, plan) REFERENCES builds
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
CREATE TABLE standard (
    series_id integer NOT NULL REFERENCES series, process text NOT NULL,
    run integer NOT NULL, median_us numeric NOT NULL,
    PRIMARY KEY (series_id, process, run)
);
CREATE VIEW choices AS
SELECT s.*, p.short_order, p.pairing, p.short_unroll, p.wave_unroll,
       p.tail_unroll, p.delay, p.padding, p.binding, i.words, i.over64,
       b.code_bytes, b.code_sha256, b.registers, b.loop_sha256, b.loop_offset_bytes, sys.timing_class,
       1.0 * baseline.call_us / s.call_us AS speedup_vs_e9
FROM series s JOIN series baseline USING (system, study, input)
JOIN inputs i USING (input)
JOIN systems sys USING (system)
JOIN plans p ON p.study = s.study AND p.plan = s.plan
JOIN builds b ON b.system = s.system AND b.study = s.study AND b.plan = s.plan
WHERE baseline.plan = 'e9' AND baseline.control = 0;

-- A hypothesis belongs to an edge in the tuning space, not either plan alone.
CREATE VIEW effects AS
SELECT a.system, a.timing_class, c.*,
       a.series_id AS baseline_id, b.series_id AS candidate_id,
       a.code_sha256 = b.code_sha256 AS same_kernel,
       a.loop_sha256 = b.loop_sha256 AS same_loop,
       a.loop_offset_bytes AS baseline_offset, b.loop_offset_bytes AS candidate_offset,
       a.registers AS baseline_registers, b.registers AS candidate_registers,
       a.call_us AS baseline_call_us, b.call_us AS candidate_call_us,
       a.stream_us AS baseline_stream_us, b.stream_us AS candidate_stream_us,
       1.0 * a.call_us / b.call_us AS call_speedup,
       1.0 * a.stream_us / b.stream_us AS stream_speedup
FROM contrasts c
JOIN choices a ON a.study = c.study AND a.input = c.input AND a.plan = c.baseline
JOIN choices b ON b.study = c.study AND b.input = c.input AND b.plan = c.candidate AND b.system = a.system
WHERE a.control = 0 AND b.control = 0;
