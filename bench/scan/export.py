"""Write a standalone solver with fixed plans, not a runtime selector."""
import argparse
from pathlib import Path

from manifest import cmake, digest, identity, resolve
from run import ROOT, batches

CMAKE = """cmake_minimum_required(VERSION 3.25)
project(levenshtein LANGUAGES CXX)
find_package(alpaka CONFIG REQUIRED)
add_library(levenshtein STATIC levenshtein.cpp)
target_link_libraries(levenshtein PRIVATE alpaka::alpaka)
alpaka_finalize(levenshtein)
"""

RECIPE = """ * With alpaka installed: cmake -S . -B build -DCMAKE_BUILD_TYPE=Release <options>
 *   OpenMP: -DCMAKE_CXX_FLAGS=-march=native (add -Dalpaka_DEP_OMP=OFF for serial)
 *   CUDA:   -Dalpaka_DEP_CUDA=ON -Dalpaka_DEP_OMP=OFF -Dalpaka_HOST_Cpu=OFF
 *           -Dalpaka_DEP_HWLOC=OFF -DCMAKE_CUDA_ARCHITECTURES=native
 * Then: cmake --build build
"""


def selected(backend, selection):
    if not selection:
        return resolve(cmake(ROOT), backend, {})
    folder, key = selection
    # Use the runner's source, backend and configuration checks. No times are read.
    for default, configs, _ in batches(Path(folder), backend):
        if key == default:
            return resolve(cmake(ROOT), backend, {})
        if key in configs and 'ENTRY' not in configs[key]:
            return configs[key]
    raise ValueError(f'No single-source {backend} configuration {key} in {folder}')


def cpu(flags):
    cap = flags['LEV_CPU_TEXTS']
    job = {'auto': 'adaptive', 'bounded': 'bounded', '0': 'bytes'}.get(cap, 'fixed')
    rows = cap if job == 'fixed' else '0'
    order = {'OFF': 'mixed', 'ON': 'all', 'prefix': 'prefix'}[flags['LEV_CPU_SORT_SHORT']]
    trim = 'true' if flags['LEV_CPU_TRIM'] == 'ON' else 'false'
    return f"{{{flags['LEV_CPU_PACKS']}, JobSize::{job}, {rows}, Sort::{order}, {trim}}}"


def gpu(flags):
    return ('{{Order::{LEV_GPU_ORDER}, Pairing::{LEV_GPU_PAIRING}, '
            '{LEV_GPU_SHORT_UNROLL}, {LEV_GPU_WAVE_UNROLL}, {LEV_GPU_TAIL_UNROLL}, '
            '{LEV_GPU_DELAY}, Padding::{LEV_GPU_PADDING}}}').format(**flags)


def render(source, serial, omp, cuda):
    start = source.index(' * Link this file')
    source = source[:start] + RECIPE + source[source.index('\n *\n', start) + 1:]
    plan = cpu(omp)
    if serial != omp:
        plan = f' = executor == exec::cpuSerial\n    ? Plan{cpu(serial)}\n    : Plan{plan}'
    for macro, decl in [('LEV_CPU_PACKS', f'constexpr Plan plan{plan};'),
                        ('LEV_GPU_ORDER', f'constexpr WarpPlan gpu{gpu(cuda)};')]:
        start = source.index('#ifdef ' + macro)
        end = source.index('#endif', start) + len('#endif')
        source = source[:start] + decl + source[end:]
    if 'LEV_' in source:
        raise ValueError('Unresolved tuning adapter')
    return source


def export(out, **choices):
    plans = {backend: selected(backend, choices.get(backend)) for backend in ('serial', 'omp', 'cuda')}
    solver = render((ROOT / 'levenshtein.cpp').read_text(), **plans)
    out.mkdir(parents=True)
    (out / 'CMakeLists.txt').write_text(CMAKE)
    (out / 'levenshtein.cpp').write_text(solver)
    for backend, flags in plans.items():
        print(backend, identity(backend, flags))
    print('source_sha256', digest(out / 'levenshtein.cpp'))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('out', type=Path, help='new directory')
    for backend in ('serial', 'omp', 'cuda'):
        parser.add_argument('--' + backend, nargs=2, metavar=('PLAN_DIR', 'CONFIG_ID'))
    try:
        export(**vars(parser.parse_args()))
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
