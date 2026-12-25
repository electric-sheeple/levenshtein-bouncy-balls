-- Two delay-2 copies have identical guards and gaps: max(2,2) = 2.
-- These six-setting studies also have one active-gap pair per process.
WITH cells AS (
    SELECT e.*, b.code_sha256, c.lev_gpu_padding, c.lev_gpu_delay
    FROM effects e JOIN builds b USING (backend,batch,executable_sha256,config_id)
    JOIN configs c USING (backend,config_id)
)
SELECT f.system, f.input, f.transform, f.process, f.status, f.executable_sha256,
       f.entry_index AS full_entry, w.entry_index AS wide_entry,
       f.code_sha256 = w.code_sha256 AS same_kernel,
       f.baseline_us, f.duplicate_pct, f.median_us AS full_us, w.median_us AS wide_us,
       100.0 * (w.median_us - f.median_us) / f.median_us AS wide_vs_full_pct,
       f.round_span_pct AS full_span_pct, w.round_span_pct AS wide_span_pct,
       CASE WHEN f.high_us < w.low_us THEN 'full'
            WHEN w.high_us < f.low_us THEN 'wide' ELSE 'overlap' END AS faster,
       a.median_us AS active_1_us, b.median_us AS active_2_us,
       100.0 * (b.median_us - a.median_us) / a.median_us AS active_delay_pct,
       CASE WHEN a.high_us < b.low_us THEN 'one'
            WHEN b.high_us < a.low_us THEN 'two' ELSE 'overlap' END AS active_faster
FROM cells f JOIN cells w USING (baseline_series_id)
JOIN cells a USING (baseline_series_id)
JOIN cells b USING (baseline_series_id)
WHERE f.lev_gpu_padding = 'full' AND w.lev_gpu_padding = 'wide'
  AND f.lev_gpu_delay = 2 AND w.lev_gpu_delay = 2
  AND a.lev_gpu_padding = 'active' AND b.lev_gpu_padding = 'active'
  AND a.lev_gpu_delay = 1 AND b.lev_gpu_delay = 2
ORDER BY f.system, f.input, f.transform, f.process;
