-- E10 exploratory CUDA observations; column order follows each TSV.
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
    system text NOT NULL, study text NOT NULL, plan text NOT NULL,
    code_bytes integer NOT NULL, code_sha256 text NOT NULL,
    loop_instructions integer NOT NULL, loop_opcodes_sha256 text NOT NULL,
    registers integer NOT NULL, shared_bytes integer NOT NULL,
    PRIMARY KEY (system, study, plan), FOREIGN KEY (study, plan) REFERENCES plans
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
       b.code_bytes, b.code_sha256, b.registers,
       1.0 * baseline.call_us / s.call_us AS speedup_vs_e9
FROM series s JOIN series baseline USING (system, study, input)
JOIN inputs i USING (input)
JOIN plans p ON p.study = s.study AND p.plan = s.plan
JOIN builds b ON b.system = s.system AND b.study = s.study AND b.plan = s.plan
WHERE baseline.plan = 'e9' AND baseline.control = 0;
