#include "krkrvita/font_metrics.hpp"

#include <cstdio>
#include <limits>

using krkrvita::font_em_ascent;

static_assert(font_em_ascent(1000, 1160, 880, -120) == 880);
static_assert(font_em_ascent(2048, 2376, 1802, -246) == 1802);
static_assert(font_em_ascent(2048, 1901, 1556, -492) == 1901);
static_assert(font_em_ascent(1000, 1000, 880, -120) == 1000);
static_assert(font_em_ascent(1000, 1160, 0, 0) == 1160);
static_assert(font_em_ascent(0, 1160, 880, -120) == 1160);
static_assert(font_em_ascent(1000, 1160, -1, -1001) == 1160);
static_assert(font_em_ascent(1000, 1160, 1100, 100) == 1160);
static_assert(font_em_ascent(1000, 1160, 1100, -120) == 1160);
static_assert(font_em_ascent(1000, 1160, 880, -121) == 1160);
static_assert(font_em_ascent(1000, 1160, 880, std::numeric_limits<int>::min()) == 1160);

int main() {
    std::puts("FONT_METRICS_PASS compact-em/normal-ascent/absent-table/invalid-metrics/overflow");
}
