#ifdef NDEBUG
#undef NDEBUG
#endif
#include <mem/split_span.hpp>
#include <cassert>
#include <array>
using View = mem::SplitSpan<unsigned>;
using Read = mem::SplitSpan<const unsigned>;
static_assert(std::is_convertible_v<View, Read> && !std::is_convertible_v<Read, View>);
constexpr bool check() {
    unsigned a[] = {1, 2}, b[] = {3, 4};
    View x{a, b};
    Read r = x;
    return r.size() == 4 && r[2] == 3 && r.subspan(1, 2)[1] == 3 && r.subspan(2).contiguous();
}
static_assert(check());
int main() {
    unsigned a[17]{}, b[17]{};
    for (unsigned i = 0; i < 17; i++)
        a[i] = i;
    for (unsigned k = 0; k <= 17; k++) {
        for (unsigned j = 0; j < 17 - k; j++)
            b[j] = k + j;
        View x{{a, k}, {b, 17 - k}};
        for (unsigned i = 0; i <= 17; i++)
            for (unsigned n = 0; n <= 17 - i; n++) {
                auto part = x.subspan(i, n);
                assert(part.size() == n && part.empty() == (n == 0) &&
                       part.size_bytes() == n * sizeof(unsigned));
                if (n)
                    assert(!part.first().empty());
                for (unsigned j = 0; j < n; j++)
                    assert(part[j] == i + j);
            }
    }
}
