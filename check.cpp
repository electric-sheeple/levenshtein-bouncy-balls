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

// The C interface of bddicken/languages, as levenshtein.cpp defines it.
struct distances_result_t {
    long* distances;
    int count;
};
extern "C" distances_result_t* distances(char** words, int count);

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
long check_in_place(Words& words) {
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

long check(Words words) { return check_in_place(words); }

void check_boundaries() {
    check({});
    check({"one"});
    check({"", "", "a", "a", "aaa", "b", "bb"});
    check({"", "kitten", "", "sitting", "kitten", "ab", "ba", "aa", "a", "aaaaa", "\xff\x80", "\xff\xff"});

    // Tight inter-word padding with a mostly empty warp. A lane can
    // read up to 124 bytes before its text even on a two-word list.
    const auto first_long = std::string(64, 'a') + "b";
    check({first_long, "ab"});
    check({"ba", first_long});

    // Both sides of the uniform row limit. Count high bytes in a full SIMD
    // block and in the suffix, with runs on both sides of the text in the input.
    Words runs(63, "\xff\xff");
    runs.front() = std::string(66, '\xff'); // Do not cap the 65 matches at a shorter run length.
    runs.insert(runs.begin() + 1, std::string(64, '\xff') + "a\xff");
    runs.emplace_back("");
    check(runs);
    runs.emplace_back("aaa");
    check(runs);

    // The same run can be counted by warp lanes or by a SIMD byte chunk.
    // Put hits on both sides of each boundary; zero padding is not a hit.
    Words chunks{"", std::string(130, '\xff'), "aaa"};
    for (int length : {31, 32, 33, 63, 64, 65, 127, 128, 129}) {
        auto& text = chunks.emplace_back(length, '\xff');
        text[1] = 'a';
    }
    check(chunks);

    // The last circular text still contains byte 255 after that byte disappears
    // from the wrapped patterns. A shared 'b' prevents the disjoint shortcut.
    for (char c : {'\xff', 'a'})
        check({std::string(65, c) + "b", std::string(66, c) + "b", std::string(67, '\xff') + "b"});

    // Cross the mask-building threshold without changing the table shape.
    // The alphabets first share byte 255, then have no overlap, then share it again.
    for (int span : {31, 32, 63, 64}) {
        const auto text = std::string(95, '\xff') + static_cast<char>(255 - span);
        for (char c : {'\xff', 'a', '\xff'})
            check({text, std::string(94, c) + 'b'});
    }

    // Reuse a two-block table. Switch the last block between a complete
    // vector comparison and individual bit inserts, including a one-bit tail.
    for (int tail : {64, 63, 1, 64}) {
        const auto prefix = std::string(63, '\xff') + '\xfe';
        check({prefix + std::string(tail, '\xff'), prefix + std::string(tail, '\xfe'),
               prefix + std::string(tail - 1, '\xfe') + '\xff'});
    }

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

    // A short column can span multiple trips around a warp. Equal-length
    // texts a warp apart may share masks, but never scores. Start with an
    // all-short triangle, then add runs, the cross rectangle and a tall pair.
    Words columns;
    for (int i = 0; i < 66; ++i) {
        auto& word = columns.emplace_back(64, '\xff');
        word[i % 64] = static_cast<char>(i + 1);
    }
    check(columns);
    columns.insert(columns.begin(), {"", "x", std::string(64, 'x'), "xy"});
    columns.push_back("a" + std::string(64, 'b'));
    columns.push_back("b" + std::string(1024, 'a'));
    columns.push_back(std::string(1025, 'b') + "a");
    check(columns);

    // Split a packed triangle through a slot, including a one-text tail.
    // Keep the lengths out of order and cross back to length-ranked work.
    Words strips;
    for (int i = 0; i < 258; ++i)
        strips.push_back(std::string(2 + (7 * i) % 11, char(1 + i % 127)) + "\xff");
    check(strips);
    std::ranges::reverse(strips);
    strips[17].append(64, 'x');
    check(strips);

    // Two texts can share a sweep but not a diagonal cut. Sixteen two-byte
    // patterns fit per slot: one suffix starts at the last segment, the
    // next at the first segment of the following slot.
    Words adjacent;
    for (int i = 0; i < 35; ++i)
        adjacent.push_back({static_cast<char>('a' + i % 4), static_cast<char>('A' + i / 4)});
    check(adjacent);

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

    // Reuse six slots, changing which bits are guards in each. The two
    // equal-length texts must see the new live rows in both streams.
    for (int length : {64, 31, 64}) {
        Words batch{"x" + std::string(128, 'a'), std::string(128, 'a') + "y"};
        for (int i = 0; i < (length == 64 ? 6 : 12); ++i)
            batch.push_back(std::string(length - 1, 'a') + char('b' + i));
        check(batch);
    }

    // Just past a vector boundary, fill each slot with 33 + 2 guards + 29 bits.
    // Vary the scores by slot and by text; padding must not shift either stream.
    for (int n : {5, 9, 17, 33}) {
        Words batch{"x" + std::string(128, 'a'), std::string(128, 'b') + "y"};
        for (int i = 0; i < n; ++i) {
            batch.push_back(std::string(i, 'a') + "x" + std::string(32 - i, 'b'));
            batch.push_back(std::string(i % 29, 'b') + "\xff" + std::string(28 - i % 29, 'a'));
        }
        check(batch);
    }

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

    // Straddle the hybrid split (320/321) and the short-strip cut (64/65).
    // Change which pairs belong to runs, packs and warps without moving the strings.
    Words split{alternating.substr(0, 64), alternating, "", alternating.substr(0, 320),
                "aba", alternating.substr(0, 65), std::string(322, 'a'), alternating + "xy"};
    check_in_place(split);
    std::ranges::fill(split[1], 'a');
    split[6].back() = 'b';
    check_in_place(split);

    // Four and five blocks can advance three bytes at once. Exercise every
    // remainder, then cross into the pruned scan with a nearly exact match.
    for (int n : {193, 257, 321}) {
        const auto prefix = alternating.substr(0, n - 1);
        check({prefix + "x", "y" + prefix, prefix + "xy", "xy" + prefix + "z"});
    }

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

    // Every pair has a distinct distance (the difference in suffix lengths),
    // so swapping circular owners cannot hide behind equal scores. Lengthening
    // one word switches from dual owners to split stripes: a 321-row pattern
    // beside a 513-row pattern has just one row beyond the 320-row seam.
    Words owners;
    for (int n : {1, 2, 5, 11, 23})
        owners.push_back(std::string(321 - n, 'a') + std::string(n, 'b'));
    check(owners);
    owners.front().append(192, 'c');
    check(owners);

    // Four paired owners and one split stripe. The nested suffix lengths
    // have 36 distinct differences, including the wrap to the first owner.
    Words ring;
    for (int n : {1, 2, 4, 8, 16, 32, 64, 128, 256})
        ring.push_back(std::string(513 - n, 'a') + std::string(n, '\xff'));
    check_in_place(ring);
    // Keep every address and length, but replace bits on both sides of
    // a block boundary. Only scratch capacity may survive the call.
    for (std::size_t i = 0; i < ring.size(); ++i)
        ring[i][63 + i % 2] = static_cast<char>(128 + i);
    check_in_place(ring);

    // A full and a partial height group precede 18 patterns: one past the
    // eight-lane circle limit, or two full four-lane circles.
    Words bands;
    for (int i = 0; i < 29; ++i) {
        const int n = i < 8 ? 577 : i < 11 ? 321 : 65;
        bands.push_back(std::string(n - i - 1, '\xff') + std::string(i + 1, 'a'));
    }
    std::reverse(bands.begin(), bands.end());
    check(bands);

    // A lone tall text faces 19 shorter patterns. Its last suffix pack
    // crosses a diagonal group boundary at both four and eight lanes.
    Words suffix{std::string(384, 'a') + "b"};
    for (int i = 0; i < 19; ++i) {
        const int n = i < 4 ? 320 : i < 13 ? 129 : 65;
        suffix.push_back(std::string(n - i - 1, 'a') + std::string(i + 1, '\xff'));
    }
    check(suffix);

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

    // A third warp panel must read the second boundary, not the first.
    // Shift a long match across both seams, including a one-byte final panel.
    std::string tall(2049, ' ');
    for (char& byte : tall) byte = static_cast<char>(1 + random() % 255);
    check({tall, "\xff" + tall, tall.substr(1) + "\x01", tall.substr(1024), ""});

    // At 2049 x 2050 the cheapest path can hug either edge of the
    // clipping bound. A shorter overlap misses the final 'b', so a
    // one-column error at the panel boundary loses the saving.
    const std::string overlap = std::string(1024, 'a') + "b";
    check({std::string(1024, 'x') + overlap, overlap + std::string(1025, 'y')});
    check({overlap + std::string(1024, 'y'), std::string(1025, 'x') + overlap});

    // At row 1024 the last four differences are +1,+1,-1,-1. Each -1
    // adds two to the gain. Counting just one prunes the optimum (9 edits).
    const std::string lead(1018, 'x');
    check({lead + "cbbbaaaacc", lead + "aaaaccabbaa"});

    // Two interior panels each read and overwrite the same boundary.
    // Shift by one less than the warp width, then by one more.
    const std::string four = tall + tall.substr(0, 1024);
    check({four, four.substr(31) + four.substr(0, 31), four.substr(33) + four.substr(0, 33)});

    // Same upload size, but moving a byte across the panel threshold changes
    // which pairs need scratch. Then move the scratch boundary by one byte.
    Words seams{tall.substr(0, 1024), tall.substr(1, 1026), tall.substr(2, 1025)};
    check(seams);
    seams[0].push_back(seams[1].back());
    seams[1].pop_back();
    check(seams);
    seams[2].push_back('\xff');
    check(seams);

    // Three tall words among eight long ones need only three seams.
    // In circular order the pair (1, 2) has rank 4, not a scratch index.
    check({tall.substr(0, 1027), tall.substr(3, 65), tall.substr(1, 1026), tall.substr(4, 129),
           tall.substr(2, 1025), tall.substr(5, 257), tall.substr(6, 513), tall.substr(7, 1024), "ab", ""});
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
    check_boundaries();
    std::cout << "Boundary checks passed.\n";
    if (argc == 1) return 0;
    if (argc != 2) throw std::invalid_argument("Supply one word list.");

    std::ifstream file(argv[1]);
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
