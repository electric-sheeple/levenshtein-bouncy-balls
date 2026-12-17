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
    warps::schedule(queue, words, prefix, lanes, {count, output}, [&](Index blocks, auto jobs, long* mapped) {
        queue.enqueue(onHost::ThreadSpec{Vec{blocks}, Vec{lanes}, executor},
                      KernelBundle{jobs, Triangle{count, mapped}, covered});
        if (!overlap) onHost::wait(queue);
        team(mapped);
    }, covered);
}
#else
static_assert(host);

extern "C" distances_result_t* hybrid_list(char** input, int count, unsigned threshold, bool overlap) {
    return calculate(input, count, [&](Words words, std::span<Word> ranked, Index prefix, Size workers,
                                       auto launch, Triangle result) {
        // Only pairs with two tall words keep a warp busy for many serial ticks.
        // Leave those to the CPU, along with every pair involving a uniform word.
        const auto longs = ranked.first(prefix);
        const auto first = std::ranges::partition_point(longs, [=](const Word& w) { return w.length > threshold; });
        const Index covered = first - longs.begin();
        constexpr Index panel = 32 * warps::width; // One CUDA warp, including space for drain ticks.
        if (ranked.size() < 2 || covered == ranked.size()
            || ranked.front().length > std::numeric_limits<Index>::max() - panel)
            return packs::schedule(words, ranked, prefix, workers, launch);

        std::vector<Item> items;
        items.reserve(ranked.size());
        for (auto w : ranked) items.push_back({w.data, static_cast<Index>(w.length), w.index});
        dispatch(items, prefix, covered, result.count, result.distances, overlap, [&](long* mapped) {
            if (covered > 1 || words.size() != ranked.size())
                packs::schedule(words, ranked.first(covered), covered, workers,
                                [&](auto blocks, auto jobs) { launch(blocks, jobs, mapped); });
        });
    });
}
#endif
} // namespace hybrid
