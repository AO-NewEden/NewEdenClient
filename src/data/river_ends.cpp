// SPDX-License-Identifier: GPL-3.0-only
#include "river_ends.h"

namespace neweden {

namespace {

// Aegean's river comes in from the west, and from the plateau's falls. A road crosses it, and six
// pipes take it through. Behind that, it meets a second one from the east, and both run south.
constexpr RiverEnd Aegean[]{
        {0, 910, true}, {0, 940, true}, {0, 970, true}, // west
        {386, 506, false}, {394, 514, false}, {402, 522, false}, // into the pipes
        {410, 530, false}, {418, 538, false}, {426, 546, false},
        {418, 474, true}, {426, 482, true}, {434, 490, true}, // and out of them
        {442, 498, true}, {450, 506, true}, {458, 514, true},
        {2640, 2010, true}, {2640, 2046, true}, {2640, 2080, true}, // east
        {820, 40, false}, {960, 40, false}, {1100, 40, false}, {1240, 40, false}, {1380, 40, false},
};

} // namespace

std::span<const RiverEnd> riverEnds(std::uint32_t playfield)
{
    if (playfield == 585)
        return Aegean;
    return {};
}

} // namespace neweden
