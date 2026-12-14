/**
 * CUDA adapters of the GPU race for SeqBlaze, StringZilla, karims and jacobgeisen. The caller times the entire list.
 * Each call builds the index and the match tables again. The adapters reuse only storage and the ASCII map.
 * WITH_STRINGZILLA_WARP adds the StringZilla adapter. Its lane sum uses the redux instruction of sm_80 and later.
 */
#include "list.hpp"
#include "myers_kernel.cuh"
#ifdef WITH_STRINGZILLA_WARP
#include <stringzilla/types.cuh>
#include <stringzilla/strings/ampere.cuh>
#include <stringzilla/levenshtein/simt.cuh>
#endif
#include <levenshtein.cuh>
#include <gpu_myers.cuh>

#include <cstring>
#include <numeric>
#include <stdexcept>

namespace {

constexpr int capacity = 72;
constexpr int length_limit = 1024;
constexpr int pairs = capacity * (capacity - 1) / 2;

struct Words {
    char bytes[capacity * length_limit];
    sb_i64 offsets[capacity + 1];
    int lengths[capacity];
};

struct Work {
    Words words;
    unsigned short ascii[256];
    sb_i64 pattern[pairs], text[pairs];
    int order[capacity];
    int a[pairs], m[pairs], b[pairs], n[pairs], scores[pairs];
};

void check(cudaError_t result) {
    if (result != cudaSuccess) throw std::runtime_error(cudaGetErrorString(result));
}

struct Workspace {
    Work* data;
    Workspace() {
        check(cudaHostAlloc(&data, sizeof(Work), cudaHostAllocMapped));
        for (int i = 0; i < 256; ++i) data->ascii[i] = std::min(i, 128);
    }
    ~Workspace() { cudaFreeHost(data); }

    void pack(char** input, int count) {
        auto& [bytes, offsets, lengths] = data->words;
        int offset = 0;
        for (int i = 0; i < count; ++i) {
            const auto length = std::strlen(input[i]);
            if (!length || length > length_limit) throw std::length_error("Expected 1 to 1024 bytes.");
            offsets[i] = offset;
            lengths[i] = static_cast<int>(length);
            std::memcpy(bytes + offset, input[i], length);
            offset += lengths[i];
        }
        offsets[count] = offset;
    }
};

constexpr int columns = length_limit / 64;
constexpr int warps = 4;
constexpr int threads = 32 * warps;
constexpr int slot_words = 128 * columns;

struct Slots {
    sb_u64* data;
    Slots() {
        constexpr auto bytes = (pairs + warps - 1) / warps * warps * slot_words * sizeof(sb_u64);
        check(cudaMalloc(&data, bytes));
        check(cudaMemset(data, 0, bytes));
    }
    ~Slots() { cudaFree(data); }
};

__device__ int row_start(int i, int count) {
    return i * (2 * count - 1 - i) / 2;
}

// SeqBlaze builds its own masks in zeroed slots. Each warp clears its slot before it returns.
void seqblaze(Work& work, int count) {
    static Slots slots;
    const auto& lengths = work.words.lengths;
    int k = 0;
    for (int i = 0; i < count; ++i) {
        for (int j = i + 1; j < count; ++j) {
            const bool longer = lengths[i] >= lengths[j];
            work.pattern[k] = longer ? i : j;
            work.text[k++] = longer ? j : i;
        }
    }
    const auto address = [](auto* pointer) { return reinterpret_cast<sb_u64>(pointer); };
    const auto bytes = address(work.words.bytes), offsets = address(work.words.offsets);
    const SbTables tables{bytes, offsets, bytes, offsets};
    const SbSpace space{.kind = SB_LIST, .n = sb_u64(k), .li = address(work.pattern), .lj = address(work.text)};
    const SbLev options{.mode = SB_LEV_GLOBAL, .device_words = columns, .pair_steps = length_limit + 31,
                        .sigma = 128, .map = address(work.ascii), .slots = address(slots.data),
                        .slot_words = slot_words};
    sb_lev_warp1_raw<<<(space.n + warps - 1) / warps, threads>>>(tables, space, options, work.scores);
}

#ifdef WITH_STRINGZILLA_WARP
// StringZilla uses one row per distinct byte and one row for an absent byte.
struct Pattern {
    sz_levenshtein_query_t query;
    sz_u64_t storage[256 / sizeof(sz_u64_t) + 129 * (columns + 1)];
};

// Four warps share the longer pattern. Each warp walks a different shorter text.
__global__ void warp_scores(Work* work, int count) {
    const int row = blockIdx.x;
    const int first = row + 1 + blockIdx.y * warps;
    if (first >= count) return;
    const auto& words = work->words;
    const int i = work->order[row];
    const unsigned warp = threadIdx.x / 32, lane = threadIdx.x % 32;
    __shared__ Pattern pattern;
    if (warp == 0) {
        const auto length = words.lengths[i];
        const auto stride = sz_levenshtein_query_words(length) | 1;
        sz_levenshtein_query_t query{};
        sz_levenshtein_query_prepare_simt_(words.bytes + words.offsets[i], length, stride,
                                          reinterpret_cast<sz_ptr_t>(pattern.storage), &query, lane);
        if (lane == 0) pattern.query = query;
    }
    __syncthreads();
    if (first + warp >= count) return;
    const int j = work->order[first + warp];
    const auto score = sz_levenshtein_group_score_simt_(
        &pattern.query, words.bytes + words.offsets[j], words.lengths[j], 1,
        sz_levenshtein_group_warp_k, STRINGZILLA_SSIZE_MAX, lane,
        sz_group_shuffle_up_cuda_, sz_group_shuffle_index_cuda_, sz_u32_lanes_sum_ampere);
    const int a = min(i, j), b = max(i, j);
    if (lane == 0) work->scores[row_start(a, count) + b - a - 1] = static_cast<int>(score);
}
#endif

// Use the editdist-bench cross-query function. Share one pattern across a triangular row.
template<int Width>
__device__ void cross_row(const Words& words, int count, int* scores, u64* masks) {
    const int i = blockIdx.x;
    const auto* bytes = reinterpret_cast<const u8*>(words.bytes);
    const auto* pattern = bytes + words.offsets[i];
    for (int p = threadIdx.x; p < 128 * Width; p += blockDim.x) masks[p] = 0;
    __syncthreads();
    for (int p = threadIdx.x; p < words.lengths[i]; p += blockDim.x)
        atomicOr(masks + pattern[p] * Width + p / 64, 1ull << (p % 64));
    __syncthreads();
    const int j = i + 1 + threadIdx.x;
    if (j < count)
        scores[row_start(i, count) + j - i - 1] =
            text_distance_peq<Width>(masks, words.lengths[i], bytes + words.offsets[j], words.lengths[j]);
}

__global__ void cross_rows(const Words* words, int count, int* scores) {
    __shared__ u64 masks[128 * columns];
    const auto width = (words->lengths[blockIdx.x] + 63) / 64;
    if (width <= 1) cross_row<1>(*words, count, scores, masks);
    else if (width <= 2) cross_row<2>(*words, count, scores, masks);
    else if (width <= 4) cross_row<4>(*words, count, scores, masks);
    else if (width <= 8) cross_row<8>(*words, count, scores, masks);
    else if (width <= 12) cross_row<12>(*words, count, scores, masks);
    else cross_row<columns>(*words, count, scores, masks);
}

void independent_queries(Work& work, int count) {
    auto& [bytes, offsets, lengths] = work.words;
    int k = 0;
    for (int i = 0; i < count; ++i) {
        for (int j = i + 1; j < count; ++j) {
            const bool shorter = lengths[i] <= lengths[j];
            const int a = shorter ? i : j, b = shorter ? j : i;
            work.a[k] = offsets[a];
            work.m[k] = lengths[a];
            work.b[k] = offsets[b];
            work.n[k++] = lengths[b];
        }
    }
    // jacobgeisen/cuda-edit-distance-wavefront, competing_baselines.cu, baseline B.
    myers_bitparallel_kernel<<<(k + 63) / 64, 64>>>(bytes, work.a, work.m, bytes, work.b, work.n, k, work.scores);
}

distances_result_t* run(char** input, int count, auto launch) {
    if (count > capacity) throw std::length_error("The GPU adapters accept at most 72 words.");
    static Workspace workspace;
    return lev::make_list(input, count, [&](char** words, lev::Triangle result) {
        workspace.pack(words, count);
        launch(*workspace.data, count);
        check(cudaGetLastError());
        check(cudaDeviceSynchronize());
        std::copy_n(workspace.data->scores, count * (count - 1) / 2, result.output);
    });
}

} // namespace

distances_result_t* jacobgeisen_list(char** input, int count) {
    return run(input, count, independent_queries);
}

distances_result_t* seqblaze_list(char** input, int count) {
    return run(input, count, seqblaze);
}

#ifdef WITH_STRINGZILLA_WARP
distances_result_t* stringzilla_warp_list(char** input, int count) {
    return run(input, count, [](Work& work, int n) {
        std::iota(work.order, work.order + n, 0);
        std::sort(work.order, work.order + n, [&](int i, int j) {
            return work.words.lengths[i] > work.words.lengths[j];
        });
        const dim3 grid(n - 1, (n - 1 + warps - 1) / warps);
        warp_scores<<<grid, threads>>>(&work, n);
    });
}
#endif

distances_result_t* karims_list(char** input, int count) {
    return run(input, count, [](Work& work, int n) {
        cross_rows<<<n - 1, 96>>>(&work.words, n, work.scores);
    });
}
