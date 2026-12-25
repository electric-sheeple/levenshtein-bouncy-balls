// Use the real host planner, but count the jobs instead of dispatching them.
#include <fstream>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    for (int k = 3; k < argc; ++k) {
        const auto name = std::string(argv[k]);
        std::ifstream in(name);
        std::vector<std::string> input;
        for (std::string s; std::getline(in, s);) input.push_back(s);
        if (!in.eof() || input.size() < 2) return 1;
        std::vector<char*> raw;
        for (auto& s : input) raw.push_back(s.data());
        Triangle result{static_cast<Index>(raw.size()), nullptr};
        solve(raw.data(), result, [&](Words all, std::span<Word> words, PairDomain work, Size workers, auto, Triangle) {
            packs::schedule(all, words, work, workers, [&](Size blocks, packs::Jobs jobs) {
                Size strips = 0, pairs_seen = 0, total = 0, peak = 0, rows = 0;
                for (auto tile : jobs.tiles) {
                    if (tile.height != 1) continue;
                    ++strips;
                    Size bytes = 0;
                    rows = std::max(rows, tile.texts.size());
                    for (const Word& t : tile.texts) {
                        bytes += t.length;
                        for (const Word& p : tile.patterns.group) pairs_seen += &p > &t;
                    }
                    const Size cost = bytes * divCeil(tile.slots, Size{packs::lanes});
                    peak = std::max(peak, cost);
                    total += cost;
                }
                if (pairs_seen != pairs(words.size()) - pairs(work.columns.width())) std::abort();
                std::cout << argv[1] << '\t' << argv[2] << '\t' << name.substr(7, name.size() - 11)
                          << '\t' << workers << '\t' << jobs.tiles.size() << '\t' << blocks << '\t' << strips
                          << '\t' << rows << '\t' << pairs_seen << '\t' << total << '\t' << peak << '\n';
            });
        });
    }
}
