/**
 * The driver of one race. It checks and times one list call of each entry on the same word list.
 *
 * Build: bench/build.sh cpu|multicore|gpu, or CMake with LEV_COMPARE (see experiments/README.md).
 * Usage: compare [word list]. Without a word list, the program runs the boundary checks only.
 * Multicore: OMP_NUM_THREADS=8 taskset -c 0-7 build/multicore/compare <word list>
 *
 * The entry `alpaka` is the function `distances` of the selected source. The entry `alpaka-control` times that function
 * a second time. The difference between the two shows the noise of the measurement.
 * Each timed pass follows a warm-up pass of the same function. The driver checks the result of every pass in input
 * order against the C reference of bddicken/languages. The timer excludes file input, the check and the release of
 * the result.
 * The output is a table with tabs: input, run, entry, median in µs. Lines that start with # describe the run.
 */
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <numeric>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "list.hpp"

#ifdef LEV_COMPARE_RUNTIME
void select_runtime(std::string_view algorithm);
#endif

#ifdef RACE_MULTICORE
#include <omp.h>
#include <sched.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

extern "C" {
int levenshtein_distance(const char*, const char*); // The two-row Wagner–Fischer function of the C reference.
#ifdef WITH_PATTERNS
decltype(distances) patterns_list;
#endif
#ifdef WITH_BLOCKS
decltype(distances) blocks_list;
#endif
#ifdef WITH_ROUTE_A1
decltype(distances) route_a1_list;
#endif
#ifdef WITH_A2_WIDTH
decltype(distances) g1_list, d2_list, g2_list;
#endif
#ifdef WITH_ROUTE_B
decltype(distances) route_b_list;
#endif
#ifdef WITH_ELIANCODE
decltype(distances) eliancode_list;
#endif
}

#ifdef RACE_CPU
extern "C" {
decltype(distances) bitemyapp_list, can1357_list;
std::uint64_t nekrolm_pair(const char*, std::size_t, const char*, std::size_t);
#ifdef WITH_JULIASCRIPT
std::uint64_t juliascript_pair(const char*, std::size_t, const char*, std::size_t);
#endif
}
std::uint64_t edlib_pair(const char*, std::size_t, const char*, std::size_t);
decltype(distances) rapidfuzz_list, stringzilla_list;
#endif

#ifdef RACE_GPU
#include <lev_gpu.h>
namespace packed {
decltype(::lev_gpu_init) lev_gpu_init;
}
extern "C" decltype(distances) sandsnip3r_list;
decltype(distances) eliancode_striped_list, eliancode_packed_list, seqblaze_list, karims_list, jacobgeisen_list;
#ifdef WITH_STRINGZILLA_WARP
decltype(distances) stringzilla_warp_list;
#endif
#endif

namespace {

using Size = std::size_t;
using Words = std::vector<std::string>;
using Scores = std::vector<long>;
using Pair = std::uint64_t (*)(const char*, Size, const char*, Size);
using List = decltype(&distances);
using Clock = std::chrono::steady_clock;
using Time = std::chrono::duration<double, std::micro>;

struct Release {
    void operator()(distances_result_t* result) const noexcept {
        std::free(result->distances);
        std::free(result);
    }
};

struct Input {
    Words& words;
    std::vector<char*> pointers;
    Scores expected;

    explicit Input(Words& input) : words(input) {
        for (auto& word : words) pointers.push_back(word.data());
        for (Size i = 0; i < words.size(); ++i)
            for (Size j = i + 1; j < words.size(); ++j)
                expected.push_back(levenshtein_distance(pointers[i], pointers[j]));
    }

    /// Time one call. Check every distance after the timer stops.
    Time run(List function) {
        const auto start = Clock::now();
        auto* raw = function(pointers.data(), static_cast<int>(words.size()));
        const auto elapsed = Clock::now() - start;
        std::unique_ptr<distances_result_t, Release> result{raw};
        if (!result || !result->distances || !std::cmp_equal(result->count, expected.size())
            || !std::ranges::equal(expected, std::span(result->distances, expected.size())))
            throw std::runtime_error("Incorrect list result.");
        return elapsed;
    }
};

struct Candidate {
    std::string_view name;
    List function;
#ifdef LEV_EXPERIMENTS
    std::string_view algorithm;
#endif
    std::array<double, 51> times{};

    List select() const {
#ifdef LEV_COMPARE_RUNTIME
        if (!algorithm.empty()) select_runtime(algorithm);
#endif
        return function;
    }
};

#ifdef LEV_EXPERIMENTS
#include "experiment_entries.hpp"
#endif

/// Vary the preceding implementation as well as the first one. A simple rotation keeps most neighbors fixed.
constexpr Size candidate_index(Size n, Size trial, Size position) noexcept {
    // Alternate the two ends of the order. Its reflection supplies the opposite steps for odd n.
    const Size step = position % 2 == 0 ? position / 2 : n - 1 - position / 2;
    const Size offset = (trial / n) % 2 == 0 ? step : n - 1 - step;
    return (trial + offset) % n;
}

// In a full cycle each candidate follows every other candidate twice within a trial.
static_assert([] {
    constexpr Size limit = 10;
    for (Size n = 2; n <= limit; ++n) {
        std::array<std::array<unsigned, limit>, limit> pairs{};
        for (Size i = 0; i < 2 * n; ++i) {
            std::array<bool, limit> seen{};
            for (Size j = 0; j < n; ++j) {
                const auto k = candidate_index(n, i, j);
                if (std::exchange(seen[k], true)) return false;
                if (j) ++pairs[candidate_index(n, i, j - 1)][k];
            }
        }
        for (Size a = 0; a < n; ++a)
            for (Size b = 0; b < n; ++b)
                if (a != b && pairs[a][b] != 2) return false;
    }
    return true;
}());

/// Each trial calls every candidate once, with a checked warm-up immediately before the timed pass.
void trials(Input& input, std::string_view label, int run, std::span<Candidate> candidates) {
    for (Size i = 0; i < candidates.front().times.size(); ++i) {
        for (Size j = 0; j < candidates.size(); ++j) {
            auto& entry = candidates[candidate_index(candidates.size(), i, j)];
            const auto function = entry.select();
            input.run(function);
            entry.times[i] = input.run(function).count();
        }
    }
    for (auto& entry : candidates) {
#ifdef LEV_RAW_TRIALS
        const auto precision = std::cout.precision(std::numeric_limits<double>::max_digits10);
        std::cout << "# trials\t" << label << '\t' << run << '\t' << entry.name;
        for (double us : entry.times) std::cout << '\t' << us;
        std::cout << '\n';
        std::cout.precision(precision);
#endif
        std::ranges::sort(entry.times);
        std::cout << label << '\t' << run << '\t' << entry.name << '\t'
                  << entry.times[entry.times.size() / 2] << '\n';
    }
}

#ifdef RACE_MULTICORE
/// An idle thread pool can still occupy the cores. Only the child ever starts workers, even for the checks.
void isolated(auto work) {
    std::cout.flush();
    const auto child = fork();
    if (child == 0) {
        work();
        std::cout.flush();
        std::_Exit(0);
    }
    int status;
    if (child < 0 || waitpid(child, &status, 0) != child || !WIFEXITED(status) || WEXITSTATUS(status))
        throw std::runtime_error("Multicore child failed.");
}
#endif

void measure(Input& input, std::string_view label, std::vector<Candidate> candidates) {
#ifdef RACE_MULTICORE
    for (int run = 1; run <= 3; ++run) {
        for (Size j = 0; j < candidates.size(); ++j) {
            auto& entry = candidates[candidate_index(candidates.size(), run - 1, j)];
            isolated([&] {
                input.run(entry.select());
                trials(input, label, run, {&entry, 1});
            });
        }
    }
#else
    for (auto& entry : candidates) input.run(entry.select());
#if defined(WITH_BLOCKS) || defined(WARM_UP_DEVICE)
    // Let GPU clocks settle before timing the device kernels.
    const auto start = Clock::now();
    do {
        for (auto& entry : candidates) input.run(entry.select());
    } while (Clock::now() - start < std::chrono::milliseconds(1250));
#endif
    for (int run = 1; run <= 3; ++run) trials(input, label, run, candidates);
#endif
}

#ifdef RACE_CPU
/// Charge pair-only libraries for the list traversal, byte lengths and result allocation.
template<Pair distance>
distances_result_t* all_pairs(char** input, int count) {
    return lev::make_list(input, count, [](char** words, lev::Triangle result) {
        const std::vector<std::string_view> views(words, words + result.count);
        for (Size i = 0; i < views.size(); ++i)
            for (Size j = i + 1; j < views.size(); ++j)
                result.put(i, j, distance(views[i].data(), views[i].size(), views[j].data(), views[j].size()));
    });
}
#endif

void compare(std::string_view label, Words& words) {
    Input input{words};
    std::cout << "# " << label << ": " << words.size() << " words, sum "
              << std::accumulate(input.expected.begin(), input.expected.end(), 0L) << std::endl;
#ifdef RACE_GPU
    if (words.size() > 72 || std::ranges::any_of(words, [](const auto& word) {
            return word.empty() || word.size() > 768 ||
                   std::ranges::any_of(word, [](unsigned char c) { return !c || c > 127; });
        }))
        throw std::invalid_argument("Supply at most 72 nonempty ASCII words of at most 768 bytes.");
#endif
#ifdef LEV_EXPERIMENTS
    measure(input, label, experiments);
#else
    measure(input, label, {
#ifdef WITH_A2_WIDTH
#ifdef REVERSE_A2
        {"control", distances}, {"g2", g2_list}, {"d2", d2_list}, {"g1", g1_list}, {"d1", distances},
#else
        {"d1", distances}, {"g1", g1_list}, {"d2", d2_list}, {"g2", g2_list}, {"control", distances},
#endif
#else
        {"alpaka", distances}, {"alpaka-control", distances},
#endif
#ifdef WITH_PATTERNS
        {"patterns", patterns_list},
#endif
#ifdef WITH_BLOCKS
        {"blocks", blocks_list},
#endif
#ifdef WITH_ROUTE_A1
        {"route-a1", route_a1_list},
#endif
#ifdef WITH_ROUTE_B
        {"route-b", route_b_list},
#endif
#ifdef RACE_CPU
        {"bitemyapp", bitemyapp_list},
#endif
#ifdef WITH_ELIANCODE
        {"eliancode", eliancode_list},
#endif
#ifdef RACE_CPU
        {"can1357", can1357_list},
#ifdef WITH_JULIASCRIPT
        {"juliascript", all_pairs<juliascript_pair>},
#endif
        {"nekrolm", all_pairs<nekrolm_pair>}, {"stringzilla", stringzilla_list},
        {"rapidfuzz", rapidfuzz_list}, {"edlib", all_pairs<edlib_pair>},
#endif
#ifdef RACE_GPU
        {"sandsnip3r", sandsnip3r_list},
#ifdef WITH_STRINGZILLA_WARP
        {"stringzilla-warp", stringzilla_warp_list},
#endif
        {"seqblaze", seqblaze_list}, {"karims", karims_list}, {"eliancode-packed", eliancode_packed_list},
        {"eliancode-striped", eliancode_striped_list}, {"jacobgeisen", jacobgeisen_list},
#endif
    });
#endif
}

void randomize(Words& words) {
    std::mt19937 rng{61};
    for (auto& word : words)
        for (char& byte : word) byte = static_cast<char>('a' + rng() % 26);
}

/// Check every selected experiment, or the alpaka entry of a race.
void check(Words words) {
    Input input{words};
#ifdef LEV_EXPERIMENTS
    for (auto const& entry : experiments) input.run(entry.select());
#else
    input.run(distances);
#ifdef WITH_A2_WIDTH
    input.run(g1_list);
    input.run(d2_list);
    input.run(g2_list);
#endif
#endif
}

#ifdef RACE_GPU
// Exercise both sides of each pattern width. Reuse the same slots with different bytes.
void gpu_boundaries() {
    Words words{"A", "a", "AAA", "ABC", "A"};
    for (Size length : {32, 63, 64, 65, 128, 129, 256, 257, 512, 513, 768, 769, 1024})
        words.emplace_back(length, 'A');
    for (int pass = 0; pass < 2; ++pass) {
        Input input{words};
#ifdef WITH_STRINGZILLA_WARP
        input.run(stringzilla_warp_list);
#endif
        for (auto list : {seqblaze_list, karims_list, jacobgeisen_list}) input.run(list);
        randomize(words);
    }
    // Both eliancode variants pack columns of at most 768 bits.
    std::erase_if(words, [](const auto& word) { return word.size() > 768; });
    Input input{words};
    input.run(eliancode_packed_list);
    input.run(eliancode_striped_list);
}
#endif

/// A shift of almost half a word can be cheaper than substitutions at all positions.
void band_edges() {
    for (Size shift : {191, 192, 193, 319, 320, 321}) {
        const std::string left(shift, 'a'), middle(shift + 1, 'b'), right(shift, 'c');
        check({left + middle, middle + right, middle + left, right + middle,
               left + right + "d", middle + right + "!", "?" + left + middle});
    }

    // Let different lanes set the limits. Include short texts, a partial pack and a complete last block.
    Words words;
    for (Size length : {705, 706, 721, 724, 725, 726, 749, 750, 751, 767, 768, 65, 129, 511})
        words.emplace_back(length, ' ');
    randomize(words);
    check(words);

    // The upper bound must hold for the least similar lane, even if another lane is an exact match.
    const std::string pattern = words[3];
    check({pattern, pattern, "!" + pattern.substr(1), words[4], words[5], words[6], words[7],
           pattern.substr(63), pattern.substr(64), pattern.substr(65), pattern.substr(511)});

    // 'A' and '\x81' share a bit in the alphabet filter. An overlap does not prove a match.
    check({"AB", "\x81\x82", std::string(200, 'A') + "B", std::string(200, '\x81') + "\x82",
           std::string(400, 'x') + "y"});
}

/// Test both sides of the diagonal search budget and the boundaries between panels.
void boundaries() {
#ifdef RACE_GPU
    gpu_boundaries();
#endif
#ifdef RACE_CPU
    // Disjoint single-byte alphabets test both the single-block and multiblock StringZilla kernels.
    for (Size length : {57, 750}) {
        Words runs{std::string(length, 'a'), std::string(length, 'b')};
        Input{runs}.run(stringzilla_list);
    }
#endif
    band_edges();
    // Adjacent texts can share a register. Test both parities, a partial group and a full group.
    for (Size count : {3, 6, 8, 9, 10}) {
        Words group(count, std::string(353, ' '));
        randomize(group);
        group.back() = group.front();
        check(std::move(group));
    }
    // A circular range and an external text can use different packs of the same short patterns.
    Words mixed;
    for (Size i = 0; i < 80; ++i) mixed.emplace_back(2 + i % 63, ' ');
    mixed.emplace_back(149, ' ');
    randomize(mixed);
    check(std::move(mixed));
    // Cross both hybrid cutovers: nine tall words fit one GB10 circle,
    // and 18 long words fit two. Keep runs and packed short strips on either side.
    Words split(40, std::string(31, ' '));
    for (Size i = 0; i < 9; ++i) split[i].resize(321);
    for (Size i = 9; i < 18; ++i) split[i].resize(65);
    randomize(split);
    split.back() = "aaaa";
    check(split);
    split[9].resize(321, 'x');
    check(split);
    split[9].resize(65);
    split[18].resize(65, 'y');
    check(split);
    // When the text is shorter than the block count, no diagonal activates every block.
    for (Size n : {191, 192, 193, 704, 705, 1279, 1280, 1281})
        check({"ab", "ba", "abc", std::string(n, 'x'), "x" + std::string(n - 2, 'b') + "y"});
    check({"", "abc"});
    check({"abc", "xyz"});
    // Cross a 16-bit score boundary without allocating a large square matrix.
    std::string tall(65537, '\xff');
    tall[32768] = 'a';
    check({"ab", tall, "a\xff", "ba", "", "aa"});
    check({"", "", "a", "aaaa", "a", "ba", "ab", "abc", "\x80\xff", "\xff\xff"});
    const std::string shared(129, 'q');
    check({shared, shared + "ab", "aba" + shared, shared + "c" + shared, shared + "d" + shared});
    Words words;
    for (Size n : {17, 31, 32, 33, 63, 64, 65, 127, 128, 129, 255, 256, 257, 320, 511, 512,
                   513, 641, 768, 769, 960, 1024, 1090, 1153, 1280, 1281, 1536, 1537, 2345})
        words.emplace_back(n, ' ');
    randomize(words);
    std::mt19937 rng{967};
    std::shuffle(words.begin(), words.end(), rng);
    check(words);
    // A zero byte in the device padding must not match two different bytes with a common high or low half.
    check({"\x11\x22\x33", "\x12\x23\x31", "\x10\x21", "\x01"});
    Words panels(4, std::string(1600, ' '));
    randomize(panels);
    check(panels);
    panels.emplace_back("short");
    check(panels);
    Words seed(1, std::string(320, ' '));
    randomize(seed);
    for (int edits : {0, 1, 5, 9, 10, 11, 12, 14, 16, 24, 40}) {
        Words copies(6, seed.front());
        for (auto& word : copies) {
            for (int k = 0; k < edits; ++k) {
                const Size position = rng() % word.size();
                switch (rng() % 3) {
                case 0: word.erase(position, 1); break;
                case 1: word.insert(position, 1, 'z'); break;
                default: word[position] = 'y';
                }
            }
        }
        check(copies);
    }
    // Every byte value except zero, in long words.
    words = Words(12, std::string(320, ' '));
    for (auto& word : words) {
        for (char& c : word) c = static_cast<char>(1 + rng() % 255);
        word[34] = 1;
    }
    check(words);
}

} // namespace

int main(int argc, char** argv) {
#ifdef RACE_CPU
    // eliancode reads its thread count from LEV_THREADS at its first call. Each entry of the race has one thread.
    setenv("LEV_THREADS", "1", 1);
#endif
#ifdef RACE_GPU
    lev_gpu_init(1);
    packed::lev_gpu_init(1);
#endif
    if (argc > 2) throw std::invalid_argument("Supply one word list.");
#ifdef RACE_MULTICORE
    // Do not initialize OpenMP in the parent or in eliancode. OMP_PROC_BIND can pin the calling thread
    // to one core, and all threads of eliancode would inherit that binding.
    cpu_set_t allowed;
    if (sched_getaffinity(0, sizeof(allowed), &allowed)) throw std::runtime_error("Cannot read the CPU mask.");
    const auto* requested = std::getenv("OMP_NUM_THREADS");
    const int cpus = CPU_COUNT(&allowed);
    const int threads = requested ? std::stoi(requested) : cpus;
    if (threads < 1 || threads > cpus) throw std::invalid_argument("Thread count must fit the CPU mask.");
    if (setenv("LEV_THREADS", std::to_string(threads).c_str(), 1))
        throw std::runtime_error("Cannot set LEV_THREADS.");
    isolated([&] {
        if (omp_get_dynamic() || omp_get_max_threads() != threads || threads > omp_get_thread_limit())
            throw std::runtime_error("Supply a fixed OpenMP thread count.");
        int team = 0;
#pragma omp parallel
        {
#pragma omp single
            team = omp_get_num_threads();
        }
        if (team != threads) throw std::runtime_error("OpenMP did not supply the requested team.");
        std::cout << "# Threads: " << team << "\n# CPUs:";
        for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu)
            if (CPU_ISSET(cpu, &allowed)) std::cout << ' ' << cpu;
        std::cout << '\n';
        boundaries();
    });
#else
    boundaries();
#endif
    std::cout << "# Boundary checks passed." << std::endl;
    if (argc == 1) return 0;

    std::ifstream file(argv[1]);
    Words words;
    for (std::string word; std::getline(file, word);)
        if (!word.empty()) words.push_back(word);
    if (!file.eof() || words.size() < 2) throw std::runtime_error("Cannot read the word list.");

    std::cout << "# Toolchain: " << LEV_TOOLCHAIN << '\n';
    std::cout << "input\trun\timplementation\tmedian_us\n";
    compare("words", words);
    // The same lengths with random letters. This changes the repeated bytes that some entries handle with a shortcut.
    randomize(words);
    compare("letters", words);
}
