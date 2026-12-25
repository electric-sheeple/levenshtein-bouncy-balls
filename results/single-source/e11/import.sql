-- From results/single-source/e11: psql -X -d DB -f import.sql
\set ON_ERROR_STOP on
BEGIN;
CREATE SCHEMA e11;
SET LOCAL search_path = e11;
\ir schema.sql
\copy systems FROM 'systems.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy inputs FROM 'inputs.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t', NULL 'NA')
\copy plans FROM 'plans.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy series FROM 'series.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t', NULL 'NA')
\copy calls FROM 'calls.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy events FROM 'events.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy devices FROM 'devices.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy grid FROM 'grid.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
ANALYZE devices, grid, systems, inputs, plans, series, calls, events;
COMMIT;
