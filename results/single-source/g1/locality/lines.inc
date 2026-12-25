// CPU diagnostic: count multi-job 64-byte chunks, not measured cache events.
// Append to the unpatched solver before the C entry point (see lines.sh).
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>
#include <string>

int main(int argc, char** argv) {
    static_assert(host && sizeof(long) == 8);
    if (argc != 2) return 1;
    for (const char* name : {"n64", "n256", "n1024"}) {
        std::ifstream in(std::string("inputs/") + name + ".txt");
        std::vector<std::string> input;
        for (std::string s; std::getline(in, s);) input.push_back(s);
        const Size n = input.size();
        if (!in.eof() || n < 2 || n > 1024) return 1;
        std::vector<char*> raw;
        for (auto& s : input) raw.push_back(s.data());
        Triangle result{static_cast<Index>(n), nullptr};
        solve(raw.data(), result, [&](Words all, std::span<Word> words, PairDomain work, Size workers, auto, Triangle) {
            if (work.columns.width() || all.size() != words.size()) std::abort();
            packs::schedule(all, words, work, workers, [&](Size blocks, packs::Jobs jobs) {
                for (std::string layout : {"original", "packed", "shuffled"}) {
                    std::vector<std::uint16_t> map(n);
                    std::iota(map.begin(), map.end(), 0);
                    if (layout == "packed")
                        for (Size i = 0; i < n; ++i) map[words[i].index] = static_cast<std::uint16_t>(i);
                    if (layout == "shuffled") std::shuffle(map.begin(), map.end(), std::mt19937{729});

                    // Each packed short tile writes exactly the pairs above its diagonal.
                    const Size missing = jobs.tiles.size();
                    std::vector<Size> owner(pairs(n), missing);
                    for (Size job = 0; job < jobs.tiles.size(); ++job) {
                        const auto& tile = jobs.tiles[job];
                        for (const Word& t : tile.texts)
                            for (const Word& p : tile.patterns.group) {
                                if (&p <= &t) continue;
                                const auto [i, j] = std::minmax(map[t.index], map[p.index]);
                                const Size slot = i * (2 * n - 1 - i) / 2 + j - i - 1;
                                if (i == j || std::exchange(owner.at(slot), job) != missing) std::abort();
                            }
                    }
                    if (std::ranges::find(owner, missing) != owner.end()) std::abort();

                    // Include partial first/last chunks. Count each chunk at most once.
                    std::array<Size, 8> shared{};
                    std::array<double, 8> fraction{};
                    for (Size offset = 0; offset < 8; ++offset) {
                        for (Size i = 1; i < owner.size(); ++i)
                            if ((i + offset) % 8 && owner[i] != owner[i - 1]) {
                                ++shared[offset];
                                i += 7 - (i + offset) % 8; // Skip to the end of this chunk.
                            }
                        fraction[offset] = double(shared[offset]) / ((owner.size() + offset + 7) / 8);
                    }
                    const auto [lo, hi] = std::ranges::minmax(shared);
                    const auto [a, b] = std::ranges::minmax(fraction);
                    std::cout << argv[1] << '\t' << workers << '\t' << (packs::plan.sort_short ? "ON" : "OFF")
                              << '\t' << name << '\t' << layout << '\t' << owner.size() << '\t' << jobs.tiles.size()
                              << '\t' << blocks << '\t' << lo << '\t' << hi << '\t' << std::setprecision(10)
                              << a << '\t' << b << '\n';
                }
            });
        });
    }
}
