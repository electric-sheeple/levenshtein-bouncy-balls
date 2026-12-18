"""Generate a trace-only TU from the exact E7 source displayed in the map."""
import hashlib
from pathlib import Path

here = Path(__file__).resolve().parent
raw = (here.parents[1] / "docs/map/levenshtein.cpp").read_bytes()
if hashlib.sha256(raw).hexdigest() != "8eb61173a8df9bbca4e5222e44b281539f4f6337bef158144ae1c5eb0a1e5292":
    raise SystemExit("E7 source changed: review the trace hooks first")
source = raw.decode()


def replace(anchor, new):
    global source
    if source.count(anchor) != 1:
        raise SystemExit(f"ambiguous or missing trace site: {anchor}")
    source = source.replace(anchor, new)


def after(anchor, extra):
    replace(anchor, anchor + "\n" + extra)


replace("struct Triangle {", (here / "trace.hpp").read_text() + """
struct Triangle {""")
after("struct Triangle {\n    Index count;\n    long* distances;", """
    Trace* log{};
    Index job{}, worker{}, lane{};
    bool circular{};
    History* columnsLog{};
    MaskCapture evidence{};

    ALPAKA_FN_HOST_ACC History& record(const Word& text, const Word& p, Route route) const {
        const auto [i, j] = std::minmax(text.index, p.index);
        auto& r = log[i * (2 * count - 1 - i) / 2 + j - i - 1];
        r.pattern = p.index; r.text = text.index;
        r.job = job; r.worker = worker; r.lane = lane; r.route = route; r.circular = circular;
        return r.history;
    }""")
replace("Length hits = 0) const {", """Route route, Length hits = 0) const {
        record(text, pattern, route).first.mask = evidence;""")
replace("retain(run, text, n)", "retain(run, text, Route::run, n)")
replace("retain(patterns[i], text)", "retain(patterns[i], text, Route::range)")

# Follow the mask table through its views, including a retained table with no build.
after("static constexpr unsigned symbols = split ? 32 : 256;", "    mutable MaskCapture evidence{};")
after("constexpr Index shards = split ? step : 1;", """        evidence = {count * shards, split, compare, false, {}};
        Index seen = 0;""")
after("for (auto index : distribute(acc, count * shards)) {",
      "            if (index.x() < 32) seen |= 1u << index.x();")
replace("    }\n\n    ALPAKA_FN_HOST_ACC Block get(", """        if constexpr (step == 1) evidence.byLane[0] = seen;
        else for (Index w = 0; w < step; ++w) evidence.byLane[w] = warp::shfl(acc, whole, seen, w);
    }

    ALPAKA_FN_HOST_ACC Block get(""")
replace("{base + offset, blocks, width}", "{base + offset, blocks, width, evidence}")
after("const Masks table = layout.shifted(keep ? patterns.first : 0);", """        table.evidence.hit = hit;
        result.evidence = table.evidence;""")

# Read the actual specializations, not inferred defaults for a target or recipe.
after("std::array<Carry<V>, pace.delay> tail{};", "    SweepCapture observed{};")
after("const Binding binding = stages == 1 ? Binding{} : placement;", """        observed = {table.evidence, width, V::width(), Index(shape.blocks), shape.slots,
                    shape.streams, shape.local_stages, shape.workers, Index(pace.bytes),
                    pace.delay, pace.unroll, Index(length), binding.drain};""")
# Record the contributing SIMD elements / warp lanes inside score(), not
# the unrelated thread that ultimately writes the scalar to the triangle.
replace("Binding binding = {}) const {", "Binding binding, Index& positions) const {")
after("Length n = pos.rows(p.length - binding.first);",
      "            if (n) positions |= 1u << (host ? i : lane);")
replace("const long delta = wave.score(p, i, 0, part.binding);", """Index positions = 0;
                const long delta = wave.score(p, i, 0, part.binding, positions);
                positions = warp_sum(acc, positions);
                if (!lane) {
                    auto& h = result.record(text, p, Route::staged);
                    h.positions |= positions;
                    h.add(wave.observed, rows.first, rows.first + rows.take(capacity),
                          live.first, linked ? path.cap : 0);
                }""")
# CPU columns share a sweep across owners. Associate it with real output pairs
# only at finish(), after the solver inverts its own slot/stream mapping.
after("static thread_local std::vector<State> state;", """        History history{};
        result.columnsLog = &history;""")
after("part.sweep(section);", """                history.add(part.observed, begin * bits, live.end * bits, bytes.first, prune ? path.cap : 0);""")
replace("if (stop < n) whole.sweep(input.section(stop, n - stop));", """if (stop < n) {
            whole.sweep(input.section(stop, n - stop));
            history.add(whole.observed, 0, height * bits, stop, 0);
        }""")
replace("result.put(text, p, text.length + score(p, i, t));", """auto& h = result.record(text, p, packed ? Route::row : Route::columns);
                if constexpr (packed) h.add(observed, 0, width, 0, 0);
                else h = *result.columnsLog;
                result.put(text, p, text.length + score(p, i, t, {}, h.positions));""")
after("Size height = slots ? blocks(patterns.bounds(slots).front().length) : 0;", "    bool circular{};")
after("tiles.push_back({group.subspan(owner, std::min(step, n - owner)), {group, first}, count});",
      "            tiles.back().circular = true;")
replace("tiles[i].scan(acc, result, reuse ? &cache : nullptr);", """{
                result.worker = first; result.job = i;
                result.circular = tiles[i].circular;
                tiles[i].scan(acc, result, reuse ? &cache : nullptr);
            }""")
after("const Index rank = acc[layer::block].idx().x();", """        result.job = result.worker = rank;
        result.lane = warp::getLaneIdx(acc);""")
replace("if (rank < columns.count()) arc = columns.at(rank);",
        "if (rank < columns.count()) { result.circular = true; arc = columns.at(rank); }")
replace("auto launch = [&](auto blocks, auto jobs, long* mapped = nullptr) {", """auto records = onHost::allocMapped<Trace>(queue, pairs(result.count));
    std::fill_n(records.data(), pairs(result.count), Trace{});
    Size launched = 0, tiles = 0;
    auto launch = [&](auto blocks, auto jobs, long* mapped = nullptr) {
        launched = blocks;
        if constexpr (cpu) tiles = jobs.tiles.size();""")
replace("mapped ? mapped : result.distances};", "mapped ? mapped : result.distances, records.data()};")
after("else warps::schedule(queue, words, work, lanes, result, launch);",
      "    emit(records.data(), result.distances, pairs(result.count), launched, lanes, tiles, work.strips.first);")

print("#include <iostream>\n#include <string>")
print(source)
print((here / "main.cpp").read_text())
