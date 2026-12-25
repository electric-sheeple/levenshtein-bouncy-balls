-- Two delay-2 copies have identical guards and gaps: max(2,2) = 2.
-- Preserve the actual entry numbers and compare only within a process.
WITH copies AS (
    SELECT e.*, b.code_sha256, c.lev_gpu_padding
    FROM effects e JOIN builds b USING (backend,batch,executable_sha256,config_id)
    JOIN configs c USING (backend,config_id)
    WHERE c.lev_gpu_delay = 2 AND c.lev_gpu_padding IN ('full','wide')
)
SELECT f.system, f.input, f.transform, f.process, f.status, f.executable_sha256,
       f.entry_index AS full_entry, w.entry_index AS wide_entry,
       f.code_sha256 = w.code_sha256 AS same_kernel,
       f.baseline_us, f.duplicate_pct, f.median_us AS full_us, w.median_us AS wide_us,
       100.0 * (w.median_us - f.median_us) / f.median_us AS wide_vs_full_pct,
       f.round_span_pct AS full_span_pct, w.round_span_pct AS wide_span_pct,
       CASE WHEN f.high_us < w.low_us THEN 'full'
            WHEN w.high_us < f.low_us THEN 'wide' ELSE 'overlap' END AS faster
FROM copies f JOIN copies w USING (baseline_series_id)
WHERE f.lev_gpu_padding = 'full' AND w.lev_gpu_padding = 'wide'
ORDER BY f.system, f.input, f.transform, f.process;
