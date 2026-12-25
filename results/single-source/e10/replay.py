"""Generate an E10 CUDA comparison from the published single-source snapshot."""
import argparse
import csv
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
repo = here.parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('out', type=Path)
parser.add_argument('--events', action='store_true', help='measure preparation and repeated launches, not list latency')
parser.add_argument('--study', choices=['order', 'binding', 'delay', 'solver'], default='order')
args = parser.parse_args()
if args.study == 'solver' and args.events:
    parser.error('The integrated solver was measured without event instrumentation')
commit = '401d0d6' if args.study == 'solver' else 'f2e94c8'
out = args.out
out.mkdir(parents=True)


def snapshot(path):
    return subprocess.check_output(['git', 'show', f'{commit}:{path}'], cwd=repo, text=True)


def replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'not a unique anchor: {old}')
    return text.replace(old, new)


for path in ('bench/compare.cmake', 'bench/list.hpp', 'experiments/entries.cmake'):
    (out / path).parent.mkdir(exist_ok=True)
    (out / path).write_text(snapshot(path))

def settings(row):
    fields = [row[key] for key in ('short_order', 'pairing', 'short_unroll', 'wave_unroll', 'tail_unroll')]
    if args.study == 'binding':
        fields.append(str(int(row['binding'] == 'launch')))
    elif args.study == 'delay':
        fields.extend([row['delay'], str(int(row['padding'] == 'active'))])
    elif args.study == 'solver':
        fields.extend([row['delay'], row['padding']])
    return ' '.join(fields)


with (here / 'plans.tsv').open() as f:
    plans = {r['plan']: settings(r) for r in csv.DictReader(f, delimiter='\t') if r['study'] == args.study}
cmake = snapshot('CMakeLists.txt')
if args.study == 'binding':
    cmake = replace(cmake, '    set(values ${gpu_${profile}})', '''    set(values ${gpu_${profile}})
    list(POP_BACK values late)
    target_compile_definitions(${target} PRIVATE LATE_PAIR=${late})''')
if args.study == 'delay':
    cmake = replace(cmake, '    set(values ${gpu_${profile}})', '''    set(values ${gpu_${profile}})
    list(POP_BACK values adaptive delay)
    target_compile_definitions(${target} PRIVATE DELAY=${delay} ADAPT=${adaptive})''')
entries = ';'.join('gpu-' + name for name in plans)
lines = [f'set(LEV_COMPARE "{entries}")', 'set(gpu_profiles ' + ' '.join(plans) + ')']
lines.extend(f'set(gpu_{k} {v})' for k, v in plans.items())
anchor = 'set(LEV_GPU_PROFILE e9'
(out / 'CMakeLists.txt').write_text(replace(cmake, anchor, '\n'.join(lines) + '\n' + anchor))

source = snapshot('levenshtein.cpp')
if args.study == 'binding':
    source = replace(source, '    Band strips;', '''    Band strips;
#if LATE_PAIR
    bool pair = gpu.pairing == WarpPlan::equal_stride ||
                (gpu.pairing == WarpPlan::mixed_only && strips.first != 0);
#endif''')
    source = replace(source, '                const bool pair = gpu.', '#if !LATE_PAIR\n                const bool pair = gpu.')
    source = replace(source, '                return short_row<Simd', '#endif\n                return short_row<Simd')
if args.study == 'delay':
    # Diagnostic build predates the named E10 plan. Its leading guard must
    # cover *all* lanes, even when the inter-record gap is much smaller.
    source = replace(source, 'owners == 1 && pace.delay == 1', 'owners == 1 && pace.delay <= 4')
    source = replace(source, 'Schedule{.delay = 1, .unroll = gpu.', 'Schedule{.delay = DELAY, .unroll = gpu.')
    source = replace(source, 'Size bytes = table + lanes', '''const Size pad = ADAPT ? (work.strips.first ? std::min<Size>(lanes - 1, (words.front().length - 1) / width) * DELAY : 1) : lanes * DELAY;
    Size bytes = table + lanes * DELAY''')
    source = replace(source, 'bytes += Size{lanes}', 'bytes += pad')
    source = replace(source, 'table, lanes, Byte{}', 'table, lanes * DELAY, Byte{}')
    source = replace(source, 'end, lanes, Byte{}', 'end, pad, Byte{}')
driver = snapshot('bench/compare.cpp').split('int main(')[0]
sweep = snapshot('results/single-source/e9/sweep.inc')
if args.events:
    source = '#include <chrono>\nextern double preparation, device_us;\n' + source
    source = replace(source, 'std::conditional_t<cpu, queueKind::Blocking, queueKind::NonBlocking>{}',
                     'queueKind::nonBlocking, timing::enabled')
    source = replace(source, '    std::vector<Word> words;',
                     '    const auto start = std::chrono::steady_clock::now();\n    std::vector<Word> words;')
    source = replace(source, 'warps::schedule(queue, words, work, lanes, result, launch);',
                     'warps::schedule(queue, words, work, lanes, result, launch, start);')
    source = replace(source, 'Triangle result, auto launch) {', 'Triangle result, auto launch, auto start) {')
    source = replace(source, '    onHost::memcpy(queue, copy, packed, bytes);', '''
    preparation = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
    onHost::memcpy(queue, copy, packed, bytes);''')
    source = replace(source, '    launch(blocks, jobs, scores.data());', '''
    static auto begin = queue.makeEvent(), end = queue.makeEvent();
    launch(blocks, jobs, scores.data()); // warm; the upload also precedes the first event
    queue.enqueue(begin);
    constexpr int repeats = 16;
    for (int i = 0; i < repeats; ++i) launch(blocks, jobs, scores.data());
    queue.enqueue(end);
    device_us = onHost::getElapsedTime(begin, end).count() * 1e6 / repeats;''')
    driver = 'double preparation, device_us;\n' + driver
    sweep = replace(sweep, 'std::vector<std::vector<double>> times(passes, std::vector<double>(m));',
                    'std::vector times(passes, std::vector<std::array<double, 2>>(m));')
    sweep = replace(sweep, 'times[i][k] = input.run(v.select()).count();',
                    'input.run(v.select());\n                times[i][k] = {preparation, device_us};')
    sweep = replace(sweep, '<< times[i][k] <<', r"<< times[i][k][0] << '\t' << times[i][k][1] <<")
    sweep = replace(sweep, r'variant\tus', r'variant\tprepare_us\tstream_us')
    sweep = replace(sweep, 'n <= 256 ? 51 : n <= 512 ? 21 : n <= 1024 ? 9 : 5', '21')
(out / 'levenshtein.cpp').write_text(source)
(out / 'bench/compare.cpp').write_text(driver + sweep)

with tempfile.TemporaryDirectory(prefix='levenshtein-e10-') as tmp:
    lists = Path(tmp) / 'lists'
    subprocess.run([sys.executable, here.parent / 'e9/replay.py', lists], check=True)
    for name in ('standard', 'mixed', 'n256', 'one65'):
        shutil.copyfile(lists / f'{name}.txt', out / f'{name}.txt')
words = (out / 'standard.txt').read_bytes().splitlines(keepends=True)
for name, lo, hi in [('long16', 65, 750), ('long9', 750, 750), ('short56', 1, 64)]:
    (out / f'{name}.txt').write_bytes(b''.join(w for w in words if lo <= len(w.rstrip(b'\r\n')) <= hi))
