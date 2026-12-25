-- From results/single-source/e12: psql -X -d DB -f import.sql
\set ON_ERROR_STOP on
BEGIN;
CREATE SCHEMA e12;
SET LOCAL search_path = e12;
\ir schema.sql
\copy systems FROM '../e11/systems.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy plans FROM '../e11/plans.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy inputs FROM 'inputs.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy series FROM 'series.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy samples FROM 'samples.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t', NULL 'NA')
ANALYZE samples, series, inputs, plans, systems;
COMMIT;
