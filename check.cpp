/**
 * Check the distances of levenshtein.cpp against the scalar Wagner–Fischer recurrence.
 *
 * Usage: check [word list]. Without a word list, the program runs the boundary checks only.
 * With a word list, it also checks that list, the same list with random letters, and two lists of generated words.
 * CMakeLists.txt builds this program as the target `check`.
 */
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef LEV_RUNTIME_BACKEND
#include "backend.hpp"
extern "C" distances_result_t* distances(char** words, int count) noexcept;
#else
struct distances_result_t {
    long* distances;
    int count;
};
extern "C" distances_result_t* distances(char** words, int count);
#endif

namespace {

using Words = std::vector<std::string>;

/// The independent check uses the scalar Wagner–Fischer recurrence.
long distance(std::string_view a, std::string_view b) {
    std::vector<long> row(b.size() + 1);
    std::iota(row.begin(), row.end(), 0L);
    for (char c : a) {
        long diagonal = row[0]++;
        for (std::size_t j = 1; j <= b.size(); ++j) {
            const long above = row[j];
            row[j] = std::min({above + 1, row[j - 1] + 1, diagonal + (c != b[j - 1])});
            diagonal = above;
        }
    }
    return row.back();
}

/// The caller frees the distance array first, then the result.
struct FreeResult {
    void operator()(distances_result_t* result) const noexcept {
        std::free(result->distances);
        std::free(result);
    }
};

/// Check every distance in input order. Return the sum of the distances.
long check(Words words) {
    std::vector<char*> pointers;
    for (auto& word : words) pointers.push_back(word.data());
    const std::unique_ptr<distances_result_t, FreeResult> result{
        distances(pointers.data(), static_cast<int>(pointers.size()))};
    if (!result) throw std::runtime_error("The distance calculation failed.");
    long sum = 0;
    int index = 0;
    for (std::size_t i = 0; i < words.size(); ++i) {
        for (std::size_t j = i + 1; j < words.size(); ++j) {
            const auto expected = distance(words[i], words[j]);
            if (index >= result->count || result->distances[index] != expected) {
                throw std::runtime_error("Incorrect distance for words " + std::to_string(i)
                                         + " and " + std::to_string(j) + ".");
            }
            ++index;
            sum += expected;
        }
    }
    if (result->count != index) throw std::runtime_error("Incorrect pair count.");
    return sum;
}

void check_boundaries() {
    check({});
    check({"one"});
    check({"", "", "a", "a", "aaa", "b", "bb"});
    check({"", "kitten", "", "sitting", "kitten", "ab", "ba", "aa", "a", "aaaaa", "\xff\x80", "\xff\xff"});

    // Both sides of the uniform row limit. Count high bytes in a full SIMD
    // block and in the suffix, with runs on both sides of the text in the input.
    Words runs(63, "\xff\xff");
    runs.front() = std::string(66, '\xff'); // Do not cap the 65 matches at a shorter run length.
    runs.insert(runs.begin() + 1, std::string(64, '\xff') + "a\xff");
    runs.emplace_back("");
    check(runs);
    runs.emplace_back("aaa");
    check(runs);

    // The last circular text still contains byte 255 after that byte disappears
    // from the wrapped patterns. A shared 'b' prevents the disjoint shortcut.
    for (char c : {'\xff', 'a'})
        check({std::string(65, c) + "b", std::string(66, c) + "b", std::string(67, '\xff') + "b"});

    std::mt19937 random{147};
    Words words;
    for (int length : {1, 2, 31, 32, 33, 63, 64, 65, 127, 128, 129, 1024, 1025, 1031}) {
        auto& word = words.emplace_back();
        while (word.size() < static_cast<std::size_t>(length))
            word.push_back(static_cast<char>(1 + random() % 255));
    }
    auto duplicate = words.back();
    words.push_back(duplicate);
    duplicate.erase(63, 1);
    duplicate.insert(128, "x");
    words.push_back(duplicate);
    check(words);

    // Adjacent short patterns can end exactly at bit 63, with two guard rows between them.
    // Send long carries through the first and change the matches on either side of the guards.
    for (char c : {'b', static_cast<char>(255)}) {
        const auto run = [c](int n) { return std::string(n - 1, 'a') + c; };
        check({run(96), run(60), run(2), run(31), run(31), run(29), run(20), run(11), run(3), run(64)});
        check({run(67), run(29), run(20), run(11)});
        check({run(65), run(60), run(2)});

        // Sixteen patterns plus their guards fill one lane. Spill by one bit.
        Words tight{run(65), run(129), run(4)};
        tight.insert(tight.end(), 15, run(2));
        check(tight);
        tight.back() += c;
        check(tight);
    }

    // Not all 33-byte patterns fit in the first band. The 29-byte patterns
    // can still fill gaps in it. Check pairs within and across the bands.
    Words spill{"ab", "ba", std::string(80, 'a') + "b", std::string(80, 'b') + "a"};
    for (int i = 0; i < 65; ++i)
        spill.push_back(std::string(i % 33, 'a') + "c" + std::string(32 - i % 33, 'b'));
    spill.insert(spill.end(), 3, std::string(28, 'a') + "c");
    check(spill);

    // A pair of equal-length texts shares the short-pattern masks, not column state.
    check({"x" + std::string(384, 'a'), std::string(384, 'b') + "x", "ab", "ba", "xa", "bx"});

    // Partial packs, multiple batches and equal lengths in a non-sorted input.
    words.clear();
    for (int i = 0; i < 160; ++i) {
        auto& word = words.emplace_back();
        const auto length = 2 + random() % 97;
        while (word.size() < length) word.push_back(static_cast<char>('a' + random() % 3));
    }
    check(words);

    // The end of the text matches all but a few rows of the first 192-row stripe.
    // Draining a staggered scan must not turn these last deletions into substitutions.
    for (int tail : {1, 2, 3, 4}) {
        const std::string shared(192 - tail, 'x');
        check({std::string(192 + 2 * tail, 'a') + shared, shared + std::string(192 + tail, 'b')});
    }

    // End just before, at and after a section boundary, with the useful
    // matches far from the diagonal.
    std::string alternating = "a";
    for (int i = 0; i < 160; ++i) alternating += "ba";
    for (int tail : {-1, 0, 1})
        check({alternating, "c" + alternating.substr(1),
               std::string(2800, 'd') + alternating.substr(0, 191) + std::string(209 + tail, 'e')});

    // Two circular owners share the masks for their overlapping pattern ranges.
    // Include a wraparound, an unpaired owner, unused lanes and the last partial section.
    for (const auto& [count, length] : {std::pair{9, 337}, {5, 383}, {3, 1024}}) {
        Words group(count, std::string(length, ' '));
        for (auto& word : group)
            for (char& byte : word) byte = static_cast<char>(1 + random() % (count == 5 ? 255 : 3));
        group.back() = group.front();
        group[1] = group.front();
        std::rotate(group[1].begin(), group[1].begin() + length / 2, group[1].end());
        check(group);
    }

    // A circular pack wraps, then a rectangle reads a prefix of the same masks.
    // Change the pattern alphabet between calls. The text range ends at byte 255
    // and is alternately disjoint from and overlapping the pattern range.
    for (int base : {1, 253, 1}) {
        Words group;
        for (int i = 0; i < 9; ++i) {
            auto& word = group.emplace_back(383 + i % 2, ' ');
            for (char& byte : word) byte = static_cast<char>(base + random() % 3);
        }
        for (int length : {65, 80, 97}) {
            auto& word = group.emplace_back(length, static_cast<char>(255));
            word.front() = static_cast<char>(200);
        }
        check(group);

        // Add short patterns to exercise flat scans alongside the rectangle.
        // Share a byte so the range test cannot skip both scans.
        const char shared = group.front().front();
        group.insert(group.end(), {"", "aa", std::string("a") + shared, std::string(63, 'c') + shared});
        check(group);

        // Seven medium patterns fit beside a single leftover tall word after
        // reversing the scan. Check live rows at both sides of block boundaries.
        const auto sample = group.front();
        for (int length : {128, 129, 193, 320})
            group.push_back(sample.substr(sample.size() - length));
        check(group);
    }

    // Mix six to nine blocks in circular packs. Some second stripes have only one live row.
    // Revisit the same sizes with different masks after a wider batch on a disjoint alphabet.
    for (int count : {5, 10, 5}) {
        const int first = count == 5 ? 253 : 1;
        Words batch{"", std::string(323, static_cast<char>(first + 2))};
        for (int i = 0; i < count; ++i) {
            auto& word = batch.emplace_back(321 + 64 * (i % 4), ' ');
            for (char& byte : word) byte = static_cast<char>(first + random() % 3);
        }
        check(batch);
    }

    // Six equal shapes give fifteen pairs: two wavefronts can run together,
    // with an unpaired rank left over. Each needs its own panel boundaries.
    Words panels(6, std::string(1025, ' '));
    for (auto& word : panels)
        for (char& byte : word) byte = static_cast<char>(1 + random() % 255);
    check(panels);
    // Same block counts but different numbers of live bits in the last blocks.
    for (std::size_t i = 0; i < panels.size(); ++i) panels[i].append(i, '\xff');
    panels.insert(panels.begin() + 2, {"", "\xff", std::string(513, 'a') + "b"});
    check(panels);
}

void verify(const Words& words) {
    std::cout << words.size() << " words, sum " << check(words) << '\n';
}

void randomize(Words& words) {
    std::mt19937 random{61};
    for (auto& word : words)
        for (char& byte : word) byte = static_cast<char>('a' + random() % 26);
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string_view> args;
#ifdef LEV_RUNTIME_BACKEND
    bool list = false;
    bool listAlgorithms = false;
    std::string algorithm;
    std::string selected;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg{argv[i]};
        if (arg == "--list") {
            list = true;
        } else if (arg == "--list-algorithms") {
            listAlgorithms = true;
        } else if (arg == "--algorithm") {
            if (++i >= argc) throw std::invalid_argument("--algorithm requires a value.");
            algorithm = argv[i];
        } else if (arg == "--backend") {
            if (++i >= argc) throw std::invalid_argument("--backend requires a value.");
            selected = argv[i];
        } else if (!arg.empty() && arg.front() == '-') {
            throw std::invalid_argument("Unknown option: " + std::string(arg));
        } else {
            args.push_back(arg);
        }
    }

    lev::initialize(argv[0]);
    if (!lev::loadError().empty()) {
        std::cerr << lev::loadError() << '\n';
        return 1;
    }
    if (!algorithm.empty() && !lev::selectAlgorithm(algorithm)) {
        std::cerr << "Unknown algorithm: " << algorithm << '\n';
        return 1;
    }
    if (listAlgorithms) {
        for (auto const& name : lev::algorithmNames()) std::cout << name << '\n';
        return 0;
    }
    if (list) {
        for (auto const& name : lev::backendNames()) std::cout << name << '\n';
        return 0;
    }
    if (!selected.empty() && !lev::selectBackend(selected)) {
        std::cerr << "Unknown backend: " << selected << '\n';
        return 1;
    }
    if (lev::selectedBackend().empty()) {
        std::cerr << "No Alpaka backend available or invalid backend selection\n";
        return 1;
    }
#else
    for (int i = 1; i < argc; ++i) args.push_back(argv[i]);
#endif

    check_boundaries();
    std::cout << "Boundary checks passed.\n";
    if (args.empty()) return 0;
    if (args.size() != 1) throw std::invalid_argument("Supply one word list.");

    std::string path{args.front()};
    std::ifstream file(path);
    Words words;
    for (std::string word; std::getline(file, word);)
        if (!word.empty()) words.push_back(word);
    if (!file.eof() || words.size() < 2) throw std::runtime_error("Cannot read the word list.");

    std::cout << "Input: ";
    verify(words);
    randomize(words);
    std::cout << "Random letters, same lengths: ";
    verify(words);

    Words boundary;
    for (int i = 0; i < 64; ++i) boundary.emplace_back(60 + i % 11, ' ');
    randomize(boundary);
    std::cout << "Random letters, 60 to 70 bytes: ";
    verify(boundary);

    Words tall;
    for (int i = 0; i < 10; ++i) tall.emplace_back(1025 + 20 * i, ' ');
    randomize(tall);
    std::cout << "Random letters, 1025 to 1205 bytes: ";
    verify(tall);
}
