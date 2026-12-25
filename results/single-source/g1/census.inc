// Append to the standalone solver before the C entry point in a scratch build.
// Run its host scheduler but replace launch with a census of the actual tiles.
#include <fstream>
#include <iostream>
#include <set>
#include <string>

int main(int argc, char** argv) {
    for (int k = 1; k < argc; ++k) {
        std::ifstream in(argv[k]);
        std::vector<std::string> input;
        for (std::string s; std::getline(in, s);) input.push_back(s);
        if (!in.eof() || input.size() < 2) return 1;
        std::vector<char*> raw;
        for (auto& s : input) raw.push_back(s.data());
        Triangle result{static_cast<Index>(raw.size()), nullptr};
        solve(raw.data(), result, [&](Words all, std::span<Word> words, PairDomain work, Size workers, auto, Triangle) {
            if (work.columns.width() || all.size() != words.size()) std::abort();
            packs::schedule(all, words, work, workers, [&](Size blocks, packs::Jobs jobs) {
                std::set<const Word*> strips;
                Size pairs_seen = 0, singles = 0, duals = 0, masks = 0, bytes = 0, max_job = 0, ticks = 0;
                for (auto tile : jobs.tiles) {
                    const Words group = tile.patterns.group;
                    strips.insert(&group.back()); // Trimming keeps the same final pattern.
                    masks += group.size();
                    const Size packs_used = divCeil(tile.slots, Size{packs::lanes});
                    Size job = 0;
                    for (Words remaining = tile.texts; !remaining.empty();) {
                        const Size n = Texts{remaining}.streams(packs_used * packs::lanes, packs::lanes);
                        (n == 2 ? duals : singles)++;
                        ticks += remaining[0].length;
                        for (const Word& t : remaining.first(n)) {
                            job += t.length * packs_used;
                            for (const Word& p : group) pairs_seen += &p > &t;
                        }
                        remaining = remaining.subspan(n);
                    }
                    bytes += job;
                    max_job = std::max(max_job, job);
                }
                if (pairs_seen != pairs(raw.size())) std::abort();
                std::cout << argv[k] << '\t' << workers << '\t' << cpu_width << '\t' << packs::lanes
                          << '\t' << packs::flat_packs << '\t' << strips.size() << '\t' << jobs.tiles.size()
                          << '\t' << blocks << '\t' << singles << '\t' << duals << '\t' << masks << '\t'
                          << ticks << '\t' << bytes << '\t' << max_job << '\t' << pairs_seen << '\n';
            });
        });
    }
}
