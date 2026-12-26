"""Small seam test, not a throughput or holdout input. Run from repository root."""
import sys

sys.path.insert(0, 'bench/scan')
from workloads import sampler

letter = sampler('i-edge-timings/panels')
for length in (1025, 1079, 1111, 1200, 1309, 1341, 1652, 2048, 2049, 2079, 2100, 2112):
    print(''.join(chr(97 + letter(26)) for _ in range(length)))
