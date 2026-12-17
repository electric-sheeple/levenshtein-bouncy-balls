// The original split gives OpenMP uniform words and the triangle above
// 320 bytes. The fixed controls do not follow the optional list-size switch.
struct distances_result_t;
extern "C" distances_result_t* hybrid_list(char**, int, unsigned, bool);
extern "C" distances_result_t* three_way(char**, int);

extern "C" distances_result_t* distances(char** words, int count) {
#ifdef LEV_HYBRID_MIN_WORDS
    if (count >= LEV_HYBRID_MIN_WORDS) return three_way(words, count);
#endif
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
