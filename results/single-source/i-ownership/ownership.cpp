// Count actual CPU stores with the serial executor, and check device rank
// decoding on the host. See verify.sh for the two edits to a scratch copy.
#include "counted.inc"

#include <cassert>
#include <iostream>
#include <random>
#include <string>

// Pre-change order, including the old leading row of strips in the cross rectangle.
static PairRow rectangle(Index w, Index r, Index i = 0, Index j = 0) {
    return {i + r / w, j + r % w, w - r % w};
}

static PairRow reference(Band b, Index rank) {
    const Index n = b.width(), h = n / 2;
    if (rank >= pairs(n)) return rectangle(n, rank - pairs(n), 0, b.first);
    auto a = rank < h * h ? rectangle(h, rank) : rectangle((n - 1) / 2, rank - h * h, h);
    a.first = b.first + (a.owner + 1 + a.first) % n;
    a.owner += b.first;
    return a;
}

static void check_rank(Index covered, Index first, Index n, Index rank) {
    const Band columns{covered, first}, strips{first, n};
    const Index c = pairs(first) - pairs(covered), x = n - first;
    const Index jobs = columns.count() + strips.count(Band::Unit::strip);
    assert(c == columns.count() && jobs == c + (first + 1) * x - (x != 0));
    if (rank >= jobs) return;
    const auto arc = rank < c ? columns.at(rank) : strips.at(rank - c, Band::Unit::strip);
    if (rank < c) {
        const auto old = reference(columns, rank);
        assert(old.owner == arc.owner && old.first == arc.first && old.count == arc.count && arc.owner < first);
    } else {
        const auto old = rectangle(x, rank - c + 1, 0, first);
        if (!old.owner) assert(arc.owner == old.first && arc.first == first && arc.count == old.first - first);
        else assert(arc.owner == old.owner - 1 && arc.first == old.first && arc.count == old.count && arc.owner < first);
    }
}

static void ranks() {
    for (Index n = 0; n < 48; ++n)
        for (Index a = 0; a <= n; ++a)
            for (Index c = 0; c <= a; ++c) {
                const Band columns{c, a}, strips{a, n};
                const auto jobs = columns.count() + strips.count(Band::Unit::strip);
                for (Index r = 0; r <= jobs; ++r) check_rank(c, a, n, r);
            }

    std::mt19937 gen(1226);
    for (Index i = 0; i < 100000; ++i) {
        const Index n = i < 10000 ? 65536 : gen() % 65537u, a = gen() % (n + 1), c = gen() % (a + 1);
        const Band columns{c, a}, strips{a, n};
        const auto t = columns.count(), s = strips.count(Band::Unit::strip), w = strips.width();
        for (auto r : {0u, t - 1, t, t + w - 2, t + w - 1, t + s - 1, t + s, Index(gen() % (t + s + 1))})
            check_rank(c, a, n, r);
    }
}

int main() {
    static_assert(host);
    ranks();
    std::mt19937 rng{20261226};
    Size cases = 0, stores = 0, excluded = 0;
    Size singles = 0, paired = 0;
    auto test = [&](Index tall, Index short_count, Index runs, bool equal, Index first, Index end, Size workers) {
        const Index n = tall + short_count + runs;
        std::vector<std::string> strings;
        for (Index i = 0; i < tall; ++i) {
            static constexpr unsigned lengths[] = {65, 129, 193, 320, 321, 448, 577, 768, 1024, 1025};
            strings.emplace_back(equal ? 321 : lengths[rng() % std::size(lengths)], 'a');
            strings.back().back() = 'b';
        }
        for (Index i = 0; i < short_count; ++i) {
            strings.emplace_back(equal ? 31 : 2 + rng() % 63, 'c');
            strings.back().back() = 'd';
        }
        for (Index i = 0; i < runs; ++i) strings.emplace_back(i ? i * 22 : 0, 'e');
        std::shuffle(strings.begin(), strings.end(), rng);
        std::vector<char*> input;
        for (auto& s : strings) input.push_back(s.data());
        std::vector<long> seen(n * n);
        std::vector<int> rank(n, -1); // peeled runs always belong to the CPU
        const bool ok = solve(input.data(), {n, seen.data()}, [&](Words all, std::span<Word> words,
                                      PairDomain work, Size, auto launch, Triangle) {
            for (Index i = 0; i < words.size(); ++i) rank[words[i].index] = i;
            // Each logical worker runs sequentially. Inspect real output stores, not tile bounds.
            if (end) work = work.without({first, end});
            packs::schedule(all, words, work, workers, [&](Size blocks, auto jobs) {
                // Check the scheduler's contract independently of scan's compiled paths.
                for (const auto& tile : jobs.tiles) {
                    if (!packs::staged(tile.height) || tile.slots > packs::lanes / 2) continue;
                    if (tile.texts.size() == 1) ++singles;
                    else {
                        assert(tile.texts.size() == 2 && tile.texts[0].length == tile.texts[1].length);
                        ++paired;
                    }
                }
                if (blocks) launch(blocks, jobs);
            });
        });
        if (!ok) std::abort();
        for (Index i = 0; i < n; ++i) for (Index j = i + 1; j < n; ++j) {
            const auto [low, high] = std::minmax(rank[i], rank[j]);
            const bool omitted = low >= 0 && first <= Index(high) && Index(high) < end;
            if (seen[j * n + i] != !omitted) {
                std::cerr << "case " << cases << ", pair " << i << "/" << j << ", expected " << !omitted
                          << " got " << seen[j * n + i] << '\n';
                std::abort();
            }
            excluded += omitted;
            stores += !omitted;
        }
        ++cases;
    };
    // Sweep every hybrid hole spanning the long/short cut on small triangles.
    for (Index t = 0; t <= 9; ++t)
        for (Index s = 0; s <= 6; ++s)
            for (Index a = 0; a <= t; ++a)
                for (Index b = t; b <= t + s; ++b)
                    test(t, s, 2, t % 2, a, b, 4);
    // Odd/even circles and partial packs; equal staged rows enable the wide dual path.
    for (Size workers : {1, 4, 16}) {
        for (Index n = 2; n <= 36; ++n) {
            test(n, 0, 0, true, 0, 0, workers);
            test(n, 9, 5, false, 0, 0, workers);
            test(n, 9, 5, true, n / 2, n + 4, workers);
        }
        for (Index n : {31, 32, 33, 64, 65, 128, 257}) {
            test(0, n, 0, false, 0, 0, workers);
            test(5, n, 7, false, 0, 0, workers);
            test(5, n, 7, true, 3, 10, workers);
        }
    }
    assert(singles && (paired != 0) == (cpu_width >= 8));
    std::cout << "width " << cpu_width << ": " << singles << " single and " << paired
              << " paired half packs in staging range; " << cases << " schedules, " << stores
              << " single stores, " << excluded << " excluded pairs checked\n";
}
