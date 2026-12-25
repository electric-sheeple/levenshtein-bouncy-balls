-- From results/single-source/e10: psql -X -d DB -f import.sql
\set ON_ERROR_STOP on
BEGIN;
CREATE SCHEMA e10;
SET LOCAL search_path = e10;
\ir schema.sql
\copy inputs FROM 'inputs.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy plans FROM 'plans.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy builds FROM 'builds.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy series FROM 'series.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t', NULL 'NA')
\copy calls FROM 'calls.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy events FROM 'events.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy standard FROM 'standard.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
ANALYZE inputs, plans, builds, series, calls, events, standard;
COMMIT;
