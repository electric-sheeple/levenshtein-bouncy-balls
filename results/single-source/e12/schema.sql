CREATE TABLE systems (
    system text PRIMARY KEY, gpu text NOT NULL, sm integer NOT NULL,
    nvcc text NOT NULL, gcc text NOT NULL, host_core integer NOT NULL, timing_class text NOT NULL
);
CREATE TABLE plans (
    plan text PRIMARY KEY, delay integer NOT NULL, padding text NOT NULL,
    guard_bytes integer NOT NULL, kernel text NOT NULL
);
CREATE TABLE inputs (
    input text PRIMARY KEY, words integer NOT NULL, over64 integer NOT NULL,
    total_bytes integer NOT NULL, score_sum bigint NOT NULL, sha256 text NOT NULL
);
CREATE TABLE series (
    series_id integer PRIMARY KEY, system text NOT NULL REFERENCES systems,
    scope text NOT NULL CHECK (scope IN ('call','event','grid')),
    input text NOT NULL REFERENCES inputs, blocks integer NOT NULL,
    pass integer NOT NULL CHECK (pass IN (1,2)), plan text NOT NULL REFERENCES plans,
    control integer NOT NULL CHECK (control IN (0,1)),
    CHECK ((scope='grid' AND blocks>0) OR (scope<>'grid' AND blocks=0)),
    UNIQUE (system,scope,input,blocks,pass,plan,control)
);
CREATE TABLE samples (
    series_id integer NOT NULL REFERENCES series, round integer NOT NULL CHECK (round BETWEEN 1 AND 3),
    trial integer NOT NULL, position integer NOT NULL, us numeric NOT NULL CHECK (us>0), prepare_us numeric,
    PRIMARY KEY (series_id,round,trial)
);

-- All rounds have odd trial counts. Keep two independent process summaries.
CREATE VIEW rounds AS
SELECT series.*, round, us FROM series JOIN (
    SELECT series_id, round, us, row_number() OVER (PARTITION BY series_id, round ORDER BY us) AS rank
    FROM samples
) AS ordered USING (series_id) WHERE rank = CASE WHEN scope='call' THEN 26 ELSE 11 END;
CREATE VIEW medians AS
SELECT system,scope,input,blocks,pass,plan,control,us FROM (
    SELECT rounds.*, row_number() OVER (PARTITION BY series_id ORDER BY us) AS rank FROM rounds
) AS ordered WHERE rank=2;
