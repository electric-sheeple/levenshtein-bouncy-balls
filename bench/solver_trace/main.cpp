
// Input is the small, ASCII-only recipe list from collect.mjs, not a benchmark.
int main() {
    std::string key;
    int n;
    while (std::cin >> key >> n) {
        if (n < 2 || n > 16 || key.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos)
            return 1;
        std::vector<std::string> input(n);
        std::vector<char*> words;
        for (auto& s : input) {
            if (!(std::cin >> s) || s.size() > 2048) return 1;
            words.push_back(s.data());
        }
        std::cout << "{\"case\":\"" << key << "\",";
        auto* out = distances(words.data(), n);
        if (!out) return 1;
        std::free(out->distances);
        std::free(out);
    }
}
