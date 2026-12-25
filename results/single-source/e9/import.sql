-- From this directory: psql -X -d DB -f import.sql
\set ON_ERROR_STOP on
BEGIN;
CREATE SCHEMA e9;
SET LOCAL search_path = e9;
\ir schema.sql
\copy systems FROM 'systems.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy inputs FROM 'inputs.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy variants FROM 'variants.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy builds FROM 'builds.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t', NULL 'NA')
\copy sweep FROM 'sweep.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy standard FROM 'standard.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy series FROM 'series.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
\copy samples FROM 'samples.tsv' WITH (FORMAT csv, HEADER, DELIMITER E'\t')
-- Give the planner real cardinalities for joins through calls and choices.
ANALYZE systems, inputs, variants, builds, sweep, standard, series, samples;
COMMIT;
