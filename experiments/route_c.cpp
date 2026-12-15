/**
 * Route C: numeric Wagner–Fischer tiles, inspired by @psychocoderHPC's runtime-tiled experiment.
 * Build with -DLEV_EXPERIMENT=route-c and -DLEV_BACKEND=serial, omp or cuda.
 *
 * S(i,j) = i + j - distance(i,j). A gap adds zero to S, a substitution one and a match two.
 * At tick t, strip k advances tile column t-k. Its bottom edge feeds strip k+1 next tick.
 * On the CPU one vector can contain several independent wavefronts. On the GPU a warp
 * or a whole block advances one pair. Neither placement stores the matrix.
 */
#include <alpaka/alpaka.hpp>
#include <alpaka/SimdWhereExpr.hpp>
#include <alpaka/onAcc/warp.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace alpaka;
using onAcc::concepts::Acc;
using Byte = unsigned char;
using Size = std::size_t;
constexpr auto backend = std::get<0>(onHost::allBackends(onHost::enabledDeviceSpecs, exec::enabledExecutors));
constexpr auto executor = getExecutor(backend);
constexpr bool host = getApi(backend) == api::host;

struct Word {
    const Byte* text;
    unsigned length, index;
    Size offset;
    std::array<std::uint64_t, 4> alphabet{};
    bool uniform;
};

struct Pair {
    const Word *a, *b; // Shorter, longer.
    Size dest;
};

/// Turn left and top into right and bottom. The two input edges meet at corner.
template<class T, unsigned H, unsigned W>
ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE void tile(T (&left)[H], T (&top)[W], T corner,
                                             const T (&rows)[H], const T (&cols)[W]) {
    #pragma unroll
    for (unsigned h = 0; h < H; ++h) {
        T value = left[h], diagonal = corner;
        corner = value;
        #pragma unroll
        for (unsigned w = 0; w < W; ++w) {
            const T above = top[w];
            if constexpr (std::is_same_v<T, unsigned>) {
                // Inactive GPU columns are zero bytes and contribute nothing.
                const T sub = diagonal + (cols[w] != 0) + (rows[h] == cols[w]);
                value = alpaka::math::max(sub, alpaka::math::max(value, above));
            } else {
                // CPU lanes hold 255 minus the score increase from this tile's corner.
                T gain = T::fill(1);
                where(rows[h] == cols[w], gain) = Byte{2};
                value = value.min(above.min(diagonal - gain));
            }
            diagonal = above;
            top[w] = value;
        }
        left[h] = value;
    }
}

constexpr unsigned lanes = getArchSimdWidth<Byte>(api::host, deviceKind::cpu);
[[maybe_unused]] constexpr unsigned few = std::min(lanes, 4u), many = std::min(lanes, 32u);

struct Batch {
    const Pair* pairs;
    unsigned count, width;
};

/**
 * P pairs interleaved in a vector: lane g*P+p has strip g of pair p.
 * A panel has H rows per strip. Only the last strip writes the next panel's top edge.
 * Rebase both outgoing edges after each tile: S increases by at most two per step,
 * so the range inside a tile fits in a byte regardless of the word lengths.
 */
template<unsigned P, unsigned H = 8, unsigned W = 4>
void panel(Batch batch, long* output) {
    static_assert(lanes % P == 0 && 2 * (H + W) <= 255);
    using V = Simd<Byte, lanes>;
    constexpr unsigned strips = lanes / P;
    constexpr Byte origin = 255;
    unsigned m = 0, n = 0;
    for (unsigned p = 0; p < batch.count; ++p) {
        m = std::max(m, batch.pairs[p].a->length);
        n = std::max(n, batch.pairs[p].b->length);
    }
    const unsigned tiles = (m + W - 1) / W;
    const unsigned ticks = tiles + strips - 1;
    const unsigned columns = tiles * W;
    const unsigned rows = (n + H * strips - 1) / (H * strips) * (H * strips);
    const Size pitch = Size(ticks) * P + lanes;
    thread_local std::vector<Byte> work;
    work.resize(2 * pitch * W);
    Byte* const text = work.data();
    Byte* const edge = text + pitch * W;
    std::fill_n(text, pitch * W, Byte{});
    std::fill_n(edge, pitch * W, origin);

    // Right-align both words with leading NULs. Outside the real matrix extend S by
    // min(i,0)+min(j,0). Two NULs match, one NUL substitutes, so the tile needs no masks.
    for (unsigned p = 0; p < batch.count; ++p) {
        const Word& word = *batch.pairs[p].a;
        const unsigned pad = columns - word.length;
        // Reversing the tiles makes the staggered columns one contiguous SIMD load.
        for (unsigned j = pad; j < columns; ++j)
            text[(j % W) * pitch + Size(ticks - 1 - j / W) * P + p] = word.text[j - pad];
        for (unsigned j = 0; j < pad; j += W)
            for (unsigned w = 0; w < W; ++w)
                edge[Size(j + w) * P + p] -= std::min(w + 1, pad - j);
    }

    for (unsigned i = 0; i < rows; i += H * strips) {
        V y[H], left[H], top[W];
        // Assemble scalar bytes before loading vectors: a variable-index SIMD insert per byte is costly.
        Byte yBytes[H][lanes]{}, lBytes[H][lanes]{};
        for (unsigned p = 0; p < batch.count; ++p) {
            const Word& word = *batch.pairs[p].b;
            const unsigned pad = rows - word.length;
            for (unsigned g = 0; g < strips; ++g) {
                const unsigned start = i + g * H;
                const unsigned missing = pad - std::min(pad, start);
                for (unsigned h = 0; h < H; ++h) {
                    if (start + h >= pad) yBytes[h][g * P + p] = word.text[start + h - pad];
                    lBytes[h][g * P + p] = origin - std::min(h + 1, missing);
                }
            }
        }
        for (unsigned h = 0; h < H; ++h) {
            y[h].copyFrom(yBytes[h], AutoAligned{});
            left[h].copyFrom(lBytes[h], AutoAligned{});
        }
        for (unsigned w = 0; w < W; ++w) top[w] = V::fill(origin - w - 1);
        const Byte* input = edge;
        for (unsigned t = 0; t < ticks; ++t, input += W * P) {
            V x[W];
            for (unsigned w = 0; w < W; ++w) {
                x[w].copyFrom(text + w * pitch + Size(ticks - 1 - t) * P, AutoAligned{});
                const V below = top[w];
                top[w] = V([&](auto k) {
                    if constexpr (k < P) return input[w * P + k];
                    else return Byte(below[k - P]);
                });
            }
            // Relative to the new corner, subtract the old value minus 255 (mod 256).
            const V right = top[W - 1] + V::fill(1), bottom = left[H - 1] + V::fill(1);
            tile(left, top, V::fill(origin), y, x);
            for (auto& v : left) v -= right;
            for (auto& v : top) v -= bottom;
            if (t + 1 >= strips)
                for (unsigned w = 0; w < W; ++w)
                    for (unsigned p = 0; p < P; ++p)
                        edge[Size(t + 1 - strips) * (W * P) + (w * P + p)] = top[w][lanes - P + p];
        }
    }
    // Sum the increments along the bottom, starting at S(n,-pad) = -pad.
    for (unsigned p = 0; p < batch.count; ++p) {
        const auto& pair = batch.pairs[p];
        long distance = long(columns) + pair.b->length;
        for (Size j = W - 1; j < columns; j += W) distance -= origin - edge[j * P + p];
        output[pair.dest] = distance;
    }
}

struct Cpu {
    void operator()(Acc auto const& acc, Batch const* batches, long* output, Size count, Size* next) const {
        for (Size i = acc[layer::block].idx().x(); i < count; i = onAcc::atomicAdd(acc, next, Size{1})) {
            const Batch b = batches[i];
            if (b.width == few) panel<few>(b, output);
            else if (b.width == many) panel<many>(b, output);
            else panel<lanes>(b, output);
        }
    }
};

void cpu(auto& device, auto& queue, const std::vector<Pair>& jobs, long* output) {
    // Split large squares across more lanes to keep enough independent batches for a team.
    std::vector<Batch> batches;
    for (Size i = 0; i < jobs.size();) {
        const auto& pair = jobs[i];
        const Size m = pair.a->length, n = pair.b->length;
        const unsigned width = m > 128 ? few : n > 128 ? many : lanes;
        unsigned count = 1;
        while (count < width && i + count < jobs.size()) {
            const auto& other = jobs[i + count];
            if (3ul * other.b->length < n || 3ul * other.a->length < m || other.a->length > 3 * m) break;
            ++count;
        }
        batches.push_back({&pair, count, width});
        i += count;
    }
    const Size workers = std::min<Size>(batches.size(), device.getConcurrency(executor));
    alignas(128) Size next = workers;
    queue.enqueue(onHost::ThreadSpec{Vec{workers}, Vec{Size{1}}, executor},
                  KernelBundle{Cpu{}, batches.data(), output, batches.size(), &next});
}

constexpr unsigned threads = 128, warpSize = 32, warps = threads / warpSize;
constexpr unsigned blockRows = 6, capacity = blockRows * threads, warpCapacity = 8 * warpSize;
struct DevicePair {
    const Byte *x, *y;
    unsigned m, n;
    Size dest, offset;
};

enum class Scope { warp, block, panels };

/// One warp needs only shuffles. A block passes edges through alternating buffers:
/// the barrier makes the previous writes visible before the storage is reused.
template<unsigned H, unsigned W, Scope scope = Scope::warp>
ALPAKA_FN_ACC void wave(Acc auto const& acc, DevicePair pair, long* output, unsigned* scratch = nullptr) {
    constexpr bool block = scope != Scope::warp, multi = scope == Scope::panels;
    constexpr unsigned width = block ? threads : warpSize;
    static_assert(!block || W == 1);
    const unsigned lane = acc[layer::thread].idx().x() % width;
    for (unsigned base = 0; base < pair.m; base += H * width) {
        const unsigned first = base + lane * H;
        const unsigned last = alpaka::math::min((pair.m - base - 1) / H, width - 1);
        unsigned x[H], left[H]{}, top[W]{}, corner = 0;
        #pragma unroll
        for (unsigned h = 0; h < H; ++h)
            x[h] = first + h < pair.m ? pair.x[first + h] : 1;
        const unsigned tiles = (pair.n + W - 1) / W;
        for (unsigned t = 0; t < tiles + last; ++t) {
            unsigned y[W];
            #pragma unroll
            for (unsigned w = 0; w < W; ++w)
                y[w] = pair.y[std::ptrdiff_t(t * W + w) - lane * W];
            if constexpr (block) {
                auto shared = onAcc::declareSharedMdArray<unsigned, uniqueId()>(acc, CVec<unsigned, 2 * threads>{});
                unsigned* buf = &shared[(t & 1) * width];
                buf[lane] = top[0];
                onAcc::syncBlockThreads(acc);
                top[0] = lane ? buf[lane - 1] : 0;
                if constexpr (multi)
                    if (!lane && base && t < pair.n) top[0] = scratch[pair.offset + t];
            } else {
                #pragma unroll
                for (unsigned w = 0; w < W; ++w) {
                    const auto above = onAcc::warp::shflUp(acc, onAcc::warp::participation::wholeWarp, top[w], 1u);
                    top[w] = lane ? above : 0;
                }
            }
            const unsigned next = top[W - 1];
            tile(left, top, corner, x, y);
            corner = next;
            if constexpr (multi) {
                // Lane 0 consumed this column width-1 ticks ago. Only tall pairs need a saved row.
                if (base + H * width < pair.m && lane == width - 1 && t >= lane)
                    scratch[pair.offset + (t - lane)] = top[0];
            }
        }
        if (!multi || base + H * width >= pair.m) {
            if (lane == last) {
                unsigned score = 0;
                #pragma unroll
                for (unsigned h = 0; h < H; ++h)
                    if (first + h + 1 == pair.m) score = left[h];
                output[pair.dest] = pair.m + pair.n - score;
            }
            return;
        }
        if constexpr (multi) onAcc::syncBlockThreads(acc);
    }
}

struct Gpu {
    ALPAKA_FN_ACC void operator()(Acc auto const& acc, const DevicePair* jobs, long* output,
                                  Size large, Size count, unsigned* scratch) const {
        static_assert(ALPAKA_TYPEOF(acc)::getWarpSize() == warpSize, "Route C requires 32-lane warps");
        const Size block = acc[layer::block].idx().x();
        if (block < large) {
            // Keep the scratch-row accesses out of the single-panel loop.
            const auto pair = jobs[block];
            if (pair.m > capacity) return wave<blockRows, 1, Scope::panels>(acc, pair, output, scratch);
            return wave<blockRows, 1, Scope::block>(acc, pair, output);
        }
        const Size slot = large + (block - large) * warps + acc[layer::thread].idx().x() / warpSize;
        if (slot >= count) return;
        const auto pair = jobs[slot];
        if (pair.m <= warpSize) return wave<1, 2>(acc, pair, output);
        if (pair.m <= 2 * warpSize) return wave<2, 2>(acc, pair, output);
        if (pair.m <= 4 * warpSize) return wave<4, 2>(acc, pair, output);
        wave<8, 2>(acc, pair, output);
    }
};

template<class Alloc>
auto& persistent(Size size, Alloc allocate) {
    static thread_local auto data = allocate(std::max<Size>(size, 1));
    if (data.getExtents().x() < size) data = allocate(size);
    return data;
}

void gpu(auto& device, auto& queue, const std::vector<Word>& words, const std::vector<Pair>& jobs, long* output) {
    Size bytes = threads, large = 0, spill = 0;
    for (const auto& w : words) bytes += threads + w.length;
    for (const auto& pair : jobs) {
        large += pair.a->length > warpCapacity;
        if (pair.a->length > capacity) spill += pair.b->length;
    }
    const Size pairs = words.size() * (words.size() - 1) / 2;
    auto& chars = persistent(bytes, [&](Size n) { return onHost::allocMapped<Byte>(device, n); });
    auto& list = persistent(jobs.size(), [&](Size n) { return onHost::allocMapped<DevicePair>(device, n); });
    auto& scores = persistent(pairs, [&](Size n) { return onHost::allocMapped<long>(device, n); });
    auto& scratch = persistent(spill, [&](Size n) { return onHost::alloc<unsigned>(device, n); });
    // Share each gap of zeroes between the draining and starting wavefronts.
    std::memset(chars.data(), 0, bytes);
    for (const auto& w : words) std::memcpy(chars.data() + w.offset, w.text, w.length);
    Size first = 0, second = large, offset = 0;
    for (const auto& [a, b, dest] : jobs) {
        const Size slot = a->length > warpCapacity ? first++ : second++;
        list.data()[slot] = {chars.data() + a->offset, chars.data() + b->offset, a->length, b->length, dest, offset};
        if (a->length > capacity) offset += b->length;
    }
    const Size blocks = large + (jobs.size() - large + warps - 1) / warps;
    queue.enqueue(onHost::ThreadSpec{Vec{blocks}, Vec{Size{threads}}, executor},
                  KernelBundle{Gpu{}, list.data(), scores.data(), large, jobs.size(), scratch.data()});
    for (const auto& pair : jobs) output[pair.dest] = scores.data()[pair.dest];
}

void solve(char** input, unsigned count, long* output) {
    std::vector<Word> words(count);
    Size offset = threads;
    bool runs = false;
    for (unsigned i = 0; i < count; ++i) {
        const Size n = std::strlen(input[i]);
        if (n > std::numeric_limits<int>::max()) throw std::length_error("word too long");
        const auto text = reinterpret_cast<const Byte*>(input[i]);
        Word& word = words[i];
        word = {text, unsigned(n), i, offset, {}, !n || !std::memcmp(text, text + 1, n - 1)};
        runs |= n && word.uniform;
        offset += n + threads;
        for (Size j = 0; j < n; ++j) word.alphabet[text[j] / 64] |= std::uint64_t{1} << (text[j] % 64);
    }
    std::sort(words.begin(), words.end(), [](const Word& a, const Word& b) { return a.length > b.length; });
    std::vector<std::array<unsigned, 256>> freq(runs ? count : 0);
    if (runs)
        for (const auto& word : words)
            for (unsigned j = 0; j < word.length; ++j) ++freq[word.index][word.text[j]];

    // Group similar rectangles without sorting the quadratic list of pairs. Within each
    // length bucket of the longer word, visit shorter words in descending length order.
    std::vector<Pair> jobs;
    jobs.reserve(std::min<Size>(Size(count) * (count - 1) / 2, 4096));
    for (unsigned lo = 0, hi; lo < count; lo = hi) {
        hi = lo + 1;
        while (hi < count && words[hi].length / 64 == words[lo].length / 64) ++hi;
        for (unsigned u = lo + 1; u < count; ++u) {
            const auto& a = words[u];
            for (unsigned v = lo; v < std::min(u, hi); ++v) {
                const auto& b = words[v];
                const auto [i, j] = std::minmax(a.index, b.index);
                const Size dest = Size(i) * (2 * count - i - 1) / 2 + j - i - 1;
                if (a.uniform || b.uniform) {
                    // A run can match at most its length, and every such match can be used.
                    const auto& run = a.uniform ? a : b;
                    const auto& other = a.uniform ? b : a;
                    const unsigned hits = run.length ? freq[other.index][run.text[0]] : 0;
                    output[dest] = b.length - std::min(run.length, hits);
                } else if (!((a.alphabet[0] & b.alphabet[0]) | (a.alphabet[1] & b.alphabet[1]) |
                             (a.alphabet[2] & b.alphabet[2]) | (a.alphabet[3] & b.alphabet[3]))) {
                    output[dest] = b.length;
                } else {
                    jobs.push_back({&a, &b, dest});
                }
            }
        }
    }
    if (jobs.empty()) return;
    static thread_local auto device = onHost::makeDeviceSelector(backend).makeDevice(0);
    static thread_local auto queue = device.makeQueue(queueKind::blocking);
    if constexpr (host) cpu(device, queue, jobs, output);
    else gpu(device, queue, words, jobs, output);
}

} // namespace

// The caller frees the distance array first, then the result.
struct distances_result_t { long* distances; int count; };
extern "C" distances_result_t* distances(char** words, int count) noexcept {
    if (count < 0 || count > 65536 || (count && !words)) return nullptr;
    const int pairs = int(Size(count) * (count - 1) / 2);
    auto* out = static_cast<distances_result_t*>(std::malloc(sizeof(distances_result_t)));
    if (!out) return nullptr;
    *out = {static_cast<long*>(std::malloc(sizeof(long) * std::max(1, pairs))), pairs};
    if (!out->distances) { std::free(out); return nullptr; }
    try {
        if (pairs) solve(words, unsigned(count), out->distances);
        return out;
    } catch (...) {
        std::free(out->distances);
        std::free(out);
        return nullptr;
    }
}
