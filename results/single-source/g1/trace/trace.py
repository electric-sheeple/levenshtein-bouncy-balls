"""Patch an E11 replay.py --grid tree into a NEW scratch tree, never the solver.
Usage (from repo root): python3 results/single-source/g1/trace/trace.py GRID OUT
The existing E11 comparison accepts any distinct prefixes 1..2556. Example:
(cd OUT && bin-build/bin/compare 87 88 89 > times.tsv).
"""
import argparse
from hashlib import sha256
from pathlib import Path
from shutil import copyfile
import subprocess

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('grid', type=Path)
p.add_argument('out', type=Path)
args = p.parse_args()
cm, cpp, driver, words = 'CMakeLists.txt', 'levenshtein.cpp', 'bench/compare.cpp', 'w750s32l72.txt'
pins = {cm: 'de2824134ddf8865463fff6c72da789ee9b305ec76edb797db901b9d6223a725',
        cpp: '543576690e2d74bbd68f4b7f510a362d46f2bc9d9928d4ac03d9b951b340d5dc',
        driver: '4b8e267a189c23796d1f4c92d62fd8e066ee47bf86eeb482c2352a390c4957dd',
        words: '661a8ed29556706bf2fad93a580fc4902e7d3e8fbf7a09c750457cbf1694428d'}
for file, digest in pins.items():
    if sha256((args.grid / file).read_bytes()).hexdigest() != digest:
        p.error(f'{file}: expected E11 --grid replay')
args.out.mkdir(parents=True)
for file in (*pins, 'bench/list.hpp', 'bench/compare.cmake', 'experiments/entries.cmake'):
    (args.out / file).parent.mkdir(exist_ok=True)
    copyfile(args.grid / file, args.out / file)


def edit(file, before, after):
    path = args.out / file
    src = path.read_text()
    if src.count(before) != 1:
        raise ValueError(f'not a unique anchor: {before}')
    path.write_text(src.replace(before, after))


# Keep the E11 event driver and prefix controls, but take all device code,
# including the work map and clock, from F. Use its actual wide profile.
solver = subprocess.check_output(['git', 'show', '77beea9:levenshtein.cpp'], text=True)
probe = (args.out / cpp).read_text()
start = 'void schedule(auto& queue'
guard = '    const Index longest = words.front().length;'
extent = '    const Index shorts = work.strips.width();'
probe = (probe[:probe.index('/**')] + solver[solver.index('/**'):solver.index(start)]
         + probe[probe.index(start):probe.index(guard)] + solver[solver.index(guard):solver.index(extent)]
         + probe[probe.index(extent):])
(args.out / cpp).write_text(probe)
edit(cm, 'set(domain "full|active")', 'set(domain "full|active|wide")')
edit(cm, 'set(gpu_wide  reverse off 4 32 4 1 full)', 'set(gpu_wide  reverse off 4 32 4 1 wide)')
edit(cm, 'set(gpu_d2    reverse off 4 32 4 2 full)', 'set(gpu_d2    reverse off 4 32 4 2 wide)')
edit(cm, '    if(profile STREQUAL "wide")\n        target_compile_definitions(${target} PRIVATE FIXED_LAYOUT)\n    endif()', '')

# Plain wide and d2, the stock duplicate of wide, then two traced twins.
edit(cm, 'gpu-wide;gpu-d2', 'gpu-wide;gpu-d2;gpu-wide-trace;gpu-d2-trace')
edit(cm, 'gpu_profiles e9 tight wide d2 e10', 'gpu_profiles e9 tight wide d2 e10 wide-trace d2-trace')
edit(cm, '    set(values ${gpu_${profile}})', '''    if(profile MATCHES "^(wide|d2)-trace$")
        set(profile "${CMAKE_MATCH_1}")
        target_compile_definitions(${target} PRIVATE G1_TRACE)
    endif()
    set(values ${gpu_${profile}})''')

record = 'struct G1 { unsigned long long t0, t1; unsigned sm0, sm1; };'
edit(cpp, 'extern unsigned grid_limit;', f'''extern unsigned grid_limit;
#ifdef G1_TRACE
{record}
extern G1 g1_last[2556];
#endif''')
edit(cpp, '    Band strips;', '''    Band strips;
#ifdef G1_TRACE
    G1* sample = nullptr;
#endif''')
anchor = '        const Index rank = acc[layer::block].idx().x();'
edit(cpp, anchor, anchor + r'''
#if defined(G1_TRACE) && defined(__CUDA_ARCH__)
        G1 r;
        asm volatile("mov.u32 %0, %%smid; mov.u64 %1, %%clock64;" : "=r"(r.sm0), "=l"(r.t0) :: "memory");
#endif''')
anchor = '        else Wave::staged(acc, result, text, std::array{pattern}, 1, {});'
edit(cpp, anchor, anchor + r'''
#if defined(G1_TRACE) && defined(__CUDA_ARCH__)
        asm volatile("mov.u64 %0, %%clock64; mov.u32 %1, %%smid;" : "=l"(r.t1), "=r"(r.sm1) :: "memory");
        if (sample && !warp::getLaneIdx(acc)) sample[rank] = r;
#endif''')

# Dummy bank for warm + launches 1..15; separately zeroed bank for launch 16.
# All 16 instrumented launches perform the stores. No host transfers in the event.
anchor = '    const Jobs jobs{reinterpret_cast<const Word*>(copy.data()), copy.data() + bytes, longest, work.strips};'
edit(cpp, anchor, '''#ifdef G1_TRACE
    auto& dev = persistent(5112, [&](Size n) { return onHost::alloc<G1>(queue.getDevice(), n); });
    auto& buf = persistent(2556, [&](Size n) { return onHost::allocMapped<G1>(queue, n); });
    Jobs jobs{reinterpret_cast<const Word*>(copy.data()), copy.data() + bytes, longest, work.strips};
    if (grid_limit) {
        std::fill_n(buf.data(), blocks, G1{});
        onHost::memcpy(queue, dev, buf, blocks);
        jobs.sample = dev.data() + 2556;
    }
#else
''' + anchor + '''
#endif''')
anchor = '    for (int i = 0; i < repeats; ++i) launch(blocks, jobs, scores.data());'
edit(cpp, anchor, '''#ifdef G1_TRACE
    for (int i = 1; i < repeats; ++i) launch(blocks, jobs, scores.data());
    if (grid_limit) jobs.sample = dev.data();
    launch(blocks, jobs, scores.data());
#else
''' + anchor + '''
#endif''')
edit(cpp, '    onHost::wait(queue);', '''#ifdef G1_TRACE
    if (grid_limit) onHost::memcpy(queue, buf, dev, blocks);
#endif
    onHost::wait(queue);
#ifdef G1_TRACE
    if (grid_limit) std::copy_n(buf.data(), blocks, g1_last);
#endif''')

# Sample launch 16 of trial 11 per round after score/coverage validation. Defer I/O.
edit(driver, 'struct Sample {', record + '''
G1 g1_last[2556];
struct Batch {
    Size round, trial, position;
    std::string_view variant;
    std::vector<G1> ranks;
};
std::vector<Batch> batches;
struct Sample {''')
anchor = '                times[i][k] = {preparation, device_us};'
edit(driver, anchor, anchor + '''
                if (i == passes / 2 && v.name.ends_with("-trace"))
                    batches.push_back({round + 1, i + 1, j + 1, v.name,
                                       std::vector<G1>(g1_last, g1_last + grid_limit)});''')
edit(driver, '        cases.push_back(n);', '''        if (std::ranges::find(cases, n) != cases.end()) throw std::invalid_argument("Duplicate grid.");
        cases.push_back(n);''')
anchor = '        std::ranges::reverse(cases);\n    }'
edit(driver, anchor, anchor + r'''
    std::ofstream out;
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.open("ranks.tsv");
    out << "input\tround\ttrial\tposition\tvariant\trank\tsm0\tsm1\tt0\tt1\tcycles\n";
    for (const auto& b : batches) for (Size i = 0; i < b.ranks.size(); ++i) {
        const auto& r = b.ranks[i];
        if (r.sm0 == r.sm1 && r.t1 <= r.t0) throw std::runtime_error("Missing or invalid rank.");
        out << b.ranks.size() << '\t' << b.round << '\t' << b.trial << '\t' << b.position
            << '\t' << b.variant << '\t' << i << '\t' << r.sm0 << '\t' << r.sm1
            << '\t' << r.t0 << '\t' << r.t1 << '\t';
        if (r.sm0 != r.sm1) out << "NA\n";
        else out << r.t1 - r.t0 << '\n';
    }
    out.close();''')
