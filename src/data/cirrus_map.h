// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace neweden {

enum class CirrusKind {
    Bands, // broad and milky, swooping up into a hook at one end, with one clear edge and one frayed
    Feathers, // a bright spine, long strands along it, and barbs that curl away to one side
};

// Paints a map of cirrus clouds seen from below. They are fine ice, drawn hair by hair.
//
// The map is a square whose first row is in the north. Its opposite edges fit together, so it can go
// on forever. It's the same every time.
class CirrusPainter
{
public:
    // Size is the side in pixels.
    CirrusPainter(CirrusKind kind, std::uint32_t size);

    // How many clouds there are to paint. Different ones can be painted by several threads at once.
    std::size_t count() const;
    void paint(std::size_t cloud);

    // One byte for each pixel, 0 where the sky is clear. Only once all are painted.
    std::vector<std::byte> map() const;

private:
    const CirrusKind m_kind;
    const std::uint32_t m_size;
    std::vector<std::uint32_t> m_ice; // whole numbers, so that the order of painting doesn't matter
};

} // namespace neweden
