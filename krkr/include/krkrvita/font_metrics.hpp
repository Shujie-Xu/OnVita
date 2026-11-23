#pragma once

#include <cstdint>

namespace krkrvita {

constexpr int font_em_ascent(int units_per_em, int ascent,
                             int typo_ascent, int typo_descent) noexcept {
    // Keep line leading out of an em-sized drawText origin when the face
    // supplies a complete typographic em box.
    if (units_per_em > 0 && ascent > units_per_em &&
        typo_ascent > 0 && typo_ascent <= units_per_em && typo_descent <= 0 &&
        std::int64_t(typo_ascent) - typo_descent == units_per_em)
        return typo_ascent;
    return ascent;
}

} // namespace krkrvita
