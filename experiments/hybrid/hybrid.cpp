/// Compile the same solver with OpenMP and with CUDA. Each translation unit
/// uses its own alpaka executor and Word layout; only this small view crosses.
#include "levenshtein.cpp"

namespace hybrid {
struct Item {
    const unsigned char* data;
    std::uint32_t length;
    std::uint16_t index;
};

using Team = std::function<void(long*)>;
void dispatch(std::span<const Item> input, unsigned prefix, unsigned covered, unsigned count, long* output,
              bool overlap, const Team& team);

#ifdef LEV_CUDA_PART
static_assert(!host);

void dispatch(std::span<const Item> input, unsigned prefix, unsigned covered, unsigned count, long* output,
              bool overlap, const Team& team) {
    static auto device = onHost::makeDeviceSelector(backend).makeDevice(0);
    static thread_local auto queue = device.makeQueue(queueKind::NonBlocking{});
    static const Index lanes = device.getDeviceProperties().warpSize;
    std::vector<Word> words;
    words.reserve(input.size());
    for (auto w : input) words.push_back({w.data, w.length, w.index, false});

    // Keep the usual padded upload. The two executors fill disjoint slots
    // of one mapped array in original input order; schedule joins and copies once.
    const auto work = PairDomain::split({covered, static_cast<Index>(words.size())}, prefix);
    warps::schedule(queue, words, work, lanes, {count, output}, [&](Index blocks, auto jobs, long* mapped) {
        queue.enqueue(onHost::ThreadSpec{Vec{blocks}, Vec{lanes}, executor},
                      KernelBundle{jobs, Triangle{count, mapped}, covered});
        if (!overlap) onHost::wait(queue);
        team(mapped);
    });
}
#else
static_assert(host);

// GB10 experiment: bind the first ten OpenMP places to X925s, then ten
// A725s. Ownership uses block ranks, so a different binding only costs time.
struct Clusters {
    static constexpr Size big = 10;
    packs::Jobs scans, light;

    void operator()(Acc auto const& acc, Triangle result) const {
        const Size rank = acc[layer::block].idx().x();
        if (rank >= big) return light.run(acc, result, rank - big);
        scans.run(acc, result, rank);
        // Help drain the light queue, but never leave a long scan on a slow core.
        light.run(acc, result, onAcc::atomicAdd(acc, light.next, Size{1}));
    }
};

enum class Split { original, oneQueue, threeWay };

static distances_result_t* list(char** input, int count, unsigned threshold, bool overlap, Split split) {
    return calculate(input, count, [&](Words words, std::span<Word> ranked, PairDomain work, Size workers,
                                       auto launch, Triangle result) {
        const auto longs = work.columns.slice(ranked);
        const Index prefix = work.columns.end;
        const auto first = std::ranges::partition_point(longs, [=](const Word& w) { return w.length > threshold; });
        Index covered = first - longs.begin();
        Index end = ranked.size();
        if (split != Split::original) {
            // GB10 heuristics: one circle of tall pairs fits the big cores.
            // With a denser long triangle, let the GPU do it instead and
            // reserve up to 60% of the ranked words as packed short rows.
            constexpr Index circle = 2 * packs::lanes + 1;
            const bool small = covered > 1 && covered <= circle && prefix <= 2 * circle;
            if (!small) covered = 0;
            end -= std::min(end - prefix, small ? circle - 1 : end * 3 / 5);
        }
        constexpr Index panel = 32 * warps::width; // One CUDA warp, including space for drain ticks.
        const Band device{covered, end};
        if (!device.count()
            || ranked.front().length > std::numeric_limits<Index>::max() - panel)
            return packs::schedule(words, ranked, work, workers, launch);

        std::vector<Item> items;
        items.reserve(end);
        for (auto w : ranked.first(end)) items.push_back({w.data, static_cast<Index>(w.length), w.index});
        dispatch(items, prefix, covered, result.count, result.distances, overlap, [&](long* mapped) {
            if (covered < 2 && words.size() == end) return;
            packs::schedule(words, ranked, work.without(device), workers, [&](Size blocks, packs::Jobs jobs) {
                constexpr Size big = Clusters::big;
                if (split != Split::threeWay || workers != 2 * big) return launch(blocks, jobs, mapped);

                // Long-pair tiles and short strips starting on a long text
                // go to the X925s. The A725s get short texts and run counts.
                auto tiles = jobs.tiles;
                const auto light = std::ranges::partition(tiles, [](const packs::Tile& tile) {
                    return tile.height > 1 || (tile.height && tile.texts.front().length > bits);
                });
                if (light.empty() || light.size() == tiles.size()) return launch(blocks, jobs, mapped);
                alignas(getCachelineSize(api::host, deviceKind::cpu)) Size next = workers - big;
                *jobs.next = big;
                jobs.tiles = tiles.first(tiles.size() - light.size());
                launch(workers, Clusters{jobs, {light, &next}}, mapped);
            });
        });
    });
}

extern "C" distances_result_t* hybrid_list(char** input, int count, unsigned threshold, bool overlap) {
    return list(input, count, threshold, overlap, Split::original);
}

extern "C" distances_result_t* one_queue(char** input, int count) {
    return list(input, count, 320, true, Split::oneQueue);
}

extern "C" distances_result_t* three_way(char** input, int count) {
    return list(input, count, 320, true, Split::threeWay);
}
#endif
} // namespace hybrid
