// Thresholds are bytes. Only the leading triangle above this length goes to
// OpenMP, plus uniform words. The sequential control keeps exactly that split.
struct distances_result_t;
extern "C" distances_result_t* hybrid_list(char**, int, unsigned, bool);

extern "C" distances_result_t* distances(char** words, int count) {
    return hybrid_list(words, count, 320, true);
}

extern "C" distances_result_t* sequential(char** words, int count) {
    return hybrid_list(words, count, 320, false);
}

extern "C" distances_result_t* runs_only(char** words, int count) {
    return hybrid_list(words, count, ~0u, true);
}

extern "C" distances_result_t* over_256(char** words, int count) {
    return hybrid_list(words, count, 256, true);
}

extern "C" distances_result_t* over_64(char** words, int count) {
    return hybrid_list(words, count, 64, true);
}
