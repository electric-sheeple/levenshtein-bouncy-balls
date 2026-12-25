// Appended to the checked comparison driver by strips.py.
extern "C" void e8_configure(bool reverse, bool bulk, unsigned cap);

struct Variant {
    std::string name;
    List call;
    bool reverse = false, bulk = false;
    unsigned cap = 0;
};

struct Case {
    std::string label;
    Words words;
    Input input;
    long total;
    std::vector<Variant> variants{
        {"e7", entry_e7}, {"e7-control", entry_e7}, {"e8", entry_e8},
    };

    static Words load(const char* filename) {
        std::ifstream file(filename);
        Words words;
        for (std::string word; std::getline(file, word);)
            if (!word.empty()) words.push_back(word);
        if (!file.eof() || words.size() < 2 || words.size() > 65536) throw std::runtime_error("Cannot read input.");
        return words;
    }

    explicit Case(const char* filename) : label(filename), words(load(filename)), input(words),
            total(std::accumulate(input.expected.begin(), input.expected.end(), 0L)) {
        const Size n = words.size();
        const bool short_only = std::ranges::all_of(words, [](const auto& w) { return w.size() <= 64; });
        constexpr auto caps = streams_probe ? std::array{0u, 1u, 32u} : std::array{0u, 32u, 128u};
        for (bool reverse : {false, true}) {
            for (bool bulk : {false, true}) {
                for (unsigned cap : caps) {
                    if (!short_only && (reverse || cap)) continue;
                    auto suffix = std::to_string(cap);
                    if (streams_probe && cap < 2) suffix = cap ? "solo" : "paired";
                    const auto name = std::string(reverse ? "reverse-" : "sorted-") + (bulk ? "copy-" : "mapped-");
                    variants.push_back({name + suffix, entry_probe, reverse, bulk, cap});
                }
            }
        }
        for (const auto& v : variants) run(v, false);
        std::cerr << "Checked " << label << " n=" << n << " sum=" << total << std::endl;
    }

    double run(const Variant& v, bool warm) {
        e8_configure(v.reverse, v.bulk, v.cap);
        if (warm) input.run(v.call);
        return input.run(v.call).count();
    }

    void measure(int round) {
        const Size n = words.size(), m = variants.size();
        const Size passes = n <= 256 ? 51 : n <= 512 ? 21 : n <= 1024 ? 9 : 5;
        std::vector<std::vector<double>> samples(m, std::vector<double>(passes));
        for (Size i = 0; i < passes; ++i) {
            for (Size j = 0; j < m; ++j) {
                const Size v = candidate_index(m, (round - 1) * passes + i, j);
                samples[v][i] = run(variants[v], true);
            }
        }
        for (Size v = 0; v < m; ++v) {
            std::ranges::sort(samples[v]);
            std::cout << label << '\t' << n << '\t' << input.expected.size() << '\t' << total << '\t'
                      << round << '\t' << passes << '\t' << variants[v].name << '\t'
                      << samples[v][passes / 2] << '\n';
        }
        std::cout.flush();
    }
};

int main(int argc, char** argv) {
    boundaries();
    std::cerr << "Boundary checks passed. " << LEV_TOOLCHAIN << std::endl;
    if (argc == 1) return 0;
    std::vector<std::unique_ptr<Case>> cases;
    for (int i = 2; i < argc; ++i) cases.emplace_back(std::make_unique<Case>(argv[i]));
    if (std::string_view(argv[1]) == "--check") return 0;
    if (std::string_view(argv[1]) != "--measure" || cases.empty())
        throw std::invalid_argument("Expected --check or --measure and input file(s).");
    const auto start = Clock::now();
    do {
        for (const auto& v : cases.front()->variants) cases.front()->run(v, false);
    } while (Clock::now() - start < std::chrono::milliseconds(1250));
    std::cout << "input\twords\tpairs\tsum\trun\tpasses\timplementation\tmedian_us\n";
    for (int round = 1; round <= 3; ++round) {
        for (auto& c : cases) c->measure(round);
        std::ranges::reverse(cases);
    }
}
