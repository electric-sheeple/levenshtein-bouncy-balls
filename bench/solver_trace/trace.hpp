// Inserted into the solver's anonymous namespace, in a disposable copy only.
// Log at the same granularity as the output: one writer per original pair.
enum class Route : Index { missing, run, range, row, columns, staged };
struct MaskCapture {
    Index count;
    bool split, compare, hit;
    Index byLane[32]; // Bit i means this thread actually visited makeIdxMap item i.
};
struct SweepCapture {
    MaskCapture mask;
    Index bits, lanes, blocks, slots, streams, local_stages, workers;
    Index bytes, delay, unroll, length, drain;
};

struct History {
    static constexpr Index limit = 64;
    SweepCapture first;
    Index n, positions;
    Index sections[limit][8];

    ALPAKA_FN_HOST_ACC void add(SweepCapture s, Index top, Index bottom, Index start, Index cap) {
        if (!n) first = s;
        if (n < limit) {
            Index* a = sections[n];
            a[0] = top; a[1] = bottom;
            a[2] = start; a[3] = start + s.length;
            a[4] = s.blocks; a[5] = s.bytes;
            a[6] = cap; a[7] = s.drain;
        }
        ++n; // Reject overflow on the host; never silently truncate a trace.
    }
};

struct Trace {
    Index pattern, text, job, worker, lane;
    bool circular;
    Route route;
    History history;
};

void emit(const Trace* records, const long* distances, Size count,
          Size blocks, Size threads, Size tiles, Size cut) {
    using std::cout;
    cout << std::boolalpha << "\"blocks\":" << blocks << ",\"threads\":" << threads
         << ",\"tiles\":" << tiles << ",\"width\":" << (host ? cpu_width : 0) << ",\"cut\":" << cut
         << ",\"pairs\":[";
    const char* names[] = {"missing", "run", "range", "row", "columns", "staged"};
    for (Size i = 0; i < count; ++i) {
        const auto& r = records[i];
        const auto& h = r.history;
        const auto& s = h.first;
        if (r.route == Route::missing || h.n > History::limit || s.mask.count > 32 || threads > 32) {
            std::cerr << "Missing record or section overflow at pair " << i << '\n';
            std::exit(1);
        }
        if (i) cout << ',';
        cout << "{\"pattern\":" << r.pattern << ",\"text\":" << r.text << ",\"distance\":" << distances[i]
             << ",\"job\":" << r.job << ",\"worker\":" << r.worker << ",\"lane\":" << r.lane
             << ",\"route\":\"" << names[Index(r.route)] << "\",\"maskCount\":" << s.mask.count
             << ",\"split\":" << s.mask.split << ",\"compare\":" << s.mask.compare << ",\"hit\":" << s.mask.hit
             << ",\"bits\":" << s.bits << ",\"lanes\":" << s.lanes << ",\"circular\":" << r.circular;
        cout << ",\"maskLanes\":[";
        for (Index j = 0; j < s.mask.count; ++j) {
            if (j) cout << ',';
            Index owner = 0, visits = 0;
            for (Index k = 0; k < threads; ++k)
                if (s.mask.byLane[k] & (1u << j)) { owner = k; ++visits; }
            if (visits != 1) {
                std::cerr << "Expected one mask builder for index " << j << '\n';
                std::exit(1);
            }
            cout << owner;
        }
        cout << "],\"positions\":[";
        bool comma = false;
        for (Index j = 0; j < 32; ++j) if (h.positions & (1u << j)) {
            cout << (comma ? "," : "") << j;
            comma = true;
        }
        cout << ']';
        if (!h.n) cout << ",\"placement\":null,\"schedule\":null";
        else cout << ",\"placement\":{\"blocks\":" << s.blocks << ",\"slots\":" << s.slots
                  << ",\"streams\":" << s.streams << ",\"local_stages\":" << s.local_stages
                  << ",\"workers\":" << s.workers << "},\"schedule\":{\"bytes\":" << s.bytes
                  << ",\"delay\":" << s.delay << ",\"unroll\":" << s.unroll << '}';
        cout << ",\"sections\":[";
        for (Index j = 0; j < h.n; ++j) {
            if (j) cout << ',';
            cout << '[';
            for (Index k = 0; k < 8; ++k) cout << (k ? "," : "") << h.sections[j][k];
            cout << ']';
        }
        cout << "]}";
    }
    cout << "]}\n";
}
