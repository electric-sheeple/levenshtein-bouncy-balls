// Reuse Input::run, the oracle, boundaries and candidate_index from bench/compare.cpp.
struct Sample {
    std::string name;
    Words words;
    Input input;

    static Words load(const std::string& name) {
        const auto dash = name.find('-');
        std::ifstream file(name.substr(0, dash) + ".txt");
        Words words;
        for (std::string word; std::getline(file, word);) words.push_back(word);
        if (!file.eof() || words.size() < 2) throw std::runtime_error("Bad input: " + name);
        if (dash != std::string::npos) randomize(words);
        return words;
    }

    explicit Sample(std::string label) : name(label), words(load(name)), input(words) {
        for (auto v : experiments) input.run(v.select());
        std::cerr << name << ' ' << words.size() << ' '
                  << std::accumulate(input.expected.begin(), input.expected.end(), 0L) << std::endl;
    }

    void measure(Size round) {
        const Size n = words.size(), m = experiments.size();
        const Size passes = n <= 256 ? 51 : n <= 512 ? 21 : n <= 1024 ? 9 : 5;
        std::vector<std::vector<double>> times(passes, std::vector<double>(m));
        for (Size i = 0; i < passes; ++i) {
            for (Size j = 0; j < m; ++j) {
                const auto k = candidate_index(m, round * passes + i, j);
                auto v = experiments[k];
                input.run(v.select());
                times[i][k] = input.run(v.select()).count();
            }
        }
        for (Size i = 0; i < passes; ++i)
            for (Size j = 0; j < m; ++j) {
                const auto k = candidate_index(m, round * passes + i, j);
                std::cout << name << '\t' << round + 1 << '\t' << i + 1 << '\t' << j + 1 << '\t'
                          << experiments[k].name << '\t' << times[i][k] << '\n';
            }
        std::cout.flush();
    }
};

int main(int argc, char** argv) {
    boundaries();
    if (argc < 2) throw std::invalid_argument("Supply one or more list names");
    std::vector<std::unique_ptr<Sample>> cases;
    for (int i = 1; i < argc; ++i) cases.emplace_back(std::make_unique<Sample>(argv[i]));
    const auto start = Clock::now();
    do {
        for (auto v : experiments) cases.front()->input.run(v.select());
    } while (Clock::now() - start < std::chrono::milliseconds(1250));
    std::cout.precision(12);
    std::cout << "input\tround\ttrial\tposition\tvariant\tus\n";
    for (int r = 0; r < 3; ++r) {
        for (auto& sample : cases) sample->measure(r);
        std::ranges::reverse(cases);
    }
}
