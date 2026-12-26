// Exercise 32-bit panel coordinates with a 64-bit reference to the old bounds.
#include <alpaka/utility.hpp>
#include <cassert>
#include <cstdint>
#include <iostream>

using alpaka::divCeil;
using Length = std::uint32_t;
using Size = std::uint64_t;
#include "geometry.inc"

int main() {
    constexpr Length step = 1024, limit = UINT32_MAX - step;
    Size visits = 0;
    for (Length rows : {1025u, 2047u, 2048u, 2049u, 8195u, limit - 31u}) {
        for (Length bytes : {rows, limit}) {
            for (Size rate : {0, 1, 2}) {
                Corridor path{rows, bytes, bytes};
                Size cap = bytes, previous = 0, x = 0;
                path.walk<1>(rows, step, true, [&](Length row, Length probe, Frontier live) {
                    assert(row == x && probe == bytes - (rows - x));
                    if (x) {
                        assert(live.first <= probe && probe <= live.end);
                        // Synthetic seam: no gain, substitutions or matches.
                        path.tighten(row, probe, rate * x);
                        cap = std::min(cap, bytes + x - rate * x);
                    }
                    return Corridor::Edge{row - std::min(row, path.last_x()), Size{2} * row};
                }, [&](Cut cut, Length n, Frontier live, Length incoming) {
                    const Size left = (rows + cap - bytes) / 2;
                    const Size right = (bytes + cap - rows) / 2;
                    assert(cut.first == x && cut.remaining == rows - x && incoming == previous);
                    assert(live.first == x - std::min(x, left) && live.first <= previous);
                    assert(live.end == std::max(previous, std::min<Size>(bytes, x + n + right)));
                    previous = live.end;
                    x += n;
                    ++visits;
                });
                assert(x == rows && previous == bytes);
            }
        }
    }
    std::cout << visits << " panel projections checked\n";
}
