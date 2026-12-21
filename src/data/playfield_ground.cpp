// SPDX-License-Identifier: GPL-3.0-only
// The ground format was worked out by the AO-VK project (see THIRD-PARTY-NOTICES.md).
#include "playfield_ground.h"

#include "little_endian.h"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace neweden {

namespace {

constexpr std::size_t RecordHeaderSize = 12; // type, id, version

constexpr std::size_t NameOffset = RecordHeaderSize + 8;
constexpr std::size_t NameSize = 32;

constexpr std::size_t TextureNameSize = 24;
constexpr std::array JpegMark{std::byte{0xff}, std::byte{0xd8}};
constexpr std::array PngMark{std::byte{0x89}, std::byte{'P'}, std::byte{'N'}, std::byte{'G'}};

constexpr std::size_t GroundHeaderSize = 26; // up to the list of tile textures
constexpr std::array GroundMark{std::byte{'C'}, std::byte{'H'}, std::byte{'G'}, std::byte{'A'}};

// The header is followed by an archive of fields: key, type, element size, size, contents.
constexpr std::size_t FieldHeaderSize = 13;
constexpr std::uint8_t WidthKey = 4;
constexpr std::uint8_t HeightKey = 5;
constexpr std::uint8_t HeightPatchesKey = 8;
constexpr std::uint8_t SmallHeightsKey = 9;
constexpr std::uint8_t TilePatchesKey = 10;
constexpr std::uint8_t TileTypesKey = 21;
constexpr std::uint32_t MaxFieldType = 64;

// Records without tile types have other data between a tile's number and its turn.
constexpr std::uint16_t OldTileMask = 0xc0ff;

// The archive starts with text that isn't needed. Its first field is the width, a 4-byte integer.
constexpr std::array FirstField{
    std::byte{WidthKey}, std::byte{3}, std::byte{0}, std::byte{0}, std::byte{0},
    std::byte{4}, std::byte{0}, std::byte{0}, std::byte{0},
    std::byte{4}, std::byte{0}, std::byte{0}, std::byte{0}};

constexpr int MaxPatchShift = 6;
constexpr std::size_t WideHeightMark = 8; // a patch has 16-bit heights if its small heights take this

using Bytes = std::span<const std::byte>;

// Splits a field into its elements: each is a size and that many bytes.
std::optional<std::vector<Bytes>> splitElements(Bytes field)
{
    std::vector<Bytes> elements;
    while (!field.empty()) {
        if (field.size() < 4)
            return std::nullopt;
        const std::size_t size = little32(field, 0);
        field = field.subspan(4);
        if (size > field.size())
            return std::nullopt;
        elements.push_back(field.first(size));
        field = field.subspan(size);
    }
    return elements;
}

// Fills the target exactly, or returns false.
bool inflate(Bytes source, std::span<std::byte> target)
{
    uLongf size = uLongf(target.size());
    return uncompress(reinterpret_cast<Bytef *>(target.data()), &size,
                      reinterpret_cast<const Bytef *>(source.data()), uLong(source.size()))
            == Z_OK
            && size == target.size();
}

} // namespace

std::optional<std::string> readPlayfieldName(std::span<const std::byte> record, std::string &error)
{
    if (record.size() < NameOffset + NameSize) {
        error = "the playfield record is too short";
        return std::nullopt;
    }
    const auto text = record.subspan(NameOffset, NameSize);
    const auto end = std::ranges::find(text, std::byte{0});
    return std::string(reinterpret_cast<const char *>(text.data()),
                       std::size_t(end - text.begin()));
}

bool isKnownGroundFormat(std::span<const std::byte> record)
{
    return record.size() >= RecordHeaderSize + GroundMark.size()
            && std::ranges::equal(record.subspan(RecordHeaderSize, GroundMark.size()), GroundMark);
}

std::optional<PlayfieldGround> readPlayfieldGround(std::span<const std::byte> record,
                                                   std::string &error)
{
    const auto damaged = [&](const char *reason) {
        error = std::string("the ground record is damaged: ") + reason;
        return std::nullopt;
    };

    if (!isKnownGroundFormat(record)) {
        error = "the ground is stored in an unknown format";
        return std::nullopt;
    }
    Bytes data = record.subspan(RecordHeaderSize);
    if (data.size() < GroundHeaderSize || little32(data, 4) != data.size())
        return damaged("it is cut off");

    PlayfieldGround ground;
    ground.cellsAcross = little16(data, 12);
    ground.cellsDown = little16(data, 14);
    ground.cellSize = std::bit_cast<float>(little32(data, 16));
    const float heightStep = std::bit_cast<float>(little32(data, 20));
    if (!std::isfinite(ground.cellSize) || ground.cellSize <= 0 || !std::isfinite(heightStep))
        return damaged("its scale is wrong");

    const std::size_t textureCount = little16(data, 24);
    data = data.subspan(GroundHeaderSize);
    if (textureCount * 2 > data.size())
        return damaged("its list of textures is cut off");
    for (std::size_t i = 0; i < textureCount; ++i)
        ground.tileTextures.push_back(little16(data, i * 2));
    data = data.subspan(textureCount * 2);

    // Find the fields.
    const auto first = std::ranges::search(data, FirstField);
    if (first.empty())
        return damaged("its fields are missing");
    data = data.subspan(std::size_t(first.begin() - data.begin()));

    std::array<Bytes, TileTypesKey + 1> fields;
    while (data.size() >= FieldHeaderSize) {
        const auto key = std::to_integer<std::size_t>(data[0]);
        const std::uint32_t type = little32(data, 1);
        const std::size_t size = little32(data, 9);
        data = data.subspan(FieldHeaderSize);
        if (type > MaxFieldType || size > data.size())
            break; // the fields end here, and other objects follow
        if (key < fields.size())
            fields[key] = data.first(size);
        data = data.subspan(size);
    }
    if (fields[WidthKey].size() != 4 || fields[HeightKey].size() != 4)
        return damaged("its size is missing");
    ground.gridWidth = little32(fields[WidthKey], 0);
    ground.gridHeight = little32(fields[HeightKey], 0);
    if (ground.gridWidth < 2 || ground.gridHeight < 2 || ground.gridWidth > 0x10000
        || ground.gridHeight > 0x10000)
        return damaged("its size is impossible");

    const std::size_t width = ground.gridWidth;
    const std::size_t across = width - 1;
    const std::size_t down = ground.gridHeight - 1;
    if (ground.cellsAcross > across || ground.cellsDown > down)
        return damaged("it is smaller than the playfield");

    // The grid is stored in square patches, as large as fits both sides.
    const std::size_t patch = std::size_t(1)
            << std::min({std::countr_zero(across), std::countr_zero(down), MaxPatchShift});
    const std::size_t patchesAcross = across / patch;
    const std::size_t patchCount = patchesAcross * (down / patch);

    const auto heightPatches = splitElements(fields[HeightPatchesKey]);
    const auto smallHeights = splitElements(fields[SmallHeightsKey]);
    const auto tilePatches = splitElements(fields[TilePatchesKey]);
    if (!heightPatches || !smallHeights || !tilePatches || heightPatches->size() != patchCount
        || smallHeights->size() != patchCount || tilePatches->size() != patchCount)
        return damaged("the number of patches is wrong");

    // Only now is the size known to match the record, so a wrong size can't ask for gigabytes.
    ground.heights.resize(width * ground.gridHeight);
    ground.tiles.resize(across * down);

    const auto tileTypes = splitElements(fields[TileTypesKey]);
    const bool hasTileTypes = tileTypes && !tileTypes->empty() && !tileTypes->front().empty();
    const std::uint16_t tileBits = hasTileTypes ? 0xffff : OldTileMask;
    const std::size_t side = patch + 1; // neighbours share the heights along their edges
    std::vector<std::byte> bytes;
    std::vector<std::uint16_t> values(side * side);
    for (std::size_t i = 0; i < patchCount; ++i) {
        const std::size_t column = i % patchesAcross * patch;
        const std::size_t row = i / patchesAcross * patch;

        const bool wide = (*smallHeights)[i].size() == WideHeightMark;
        bytes.resize(side * side * (wide ? 2 : 1));
        if (!inflate((*heightPatches)[i], bytes))
            return damaged("a patch of heights can't be unpacked");

        // Each value is a difference: add them up down the columns, then along the rows.
        for (std::size_t n = 0; n < values.size(); ++n)
            values[n] = wide ? little16(bytes, n * 2) : std::to_integer<std::uint16_t>(bytes[n]);
        for (std::size_t n = side; n < values.size(); ++n)
            values[n] = std::uint16_t(values[n] + values[n - side]);
        for (std::size_t r = 0; r < side; ++r) {
            std::uint16_t sum = 0;
            for (std::size_t c = 0; c < side; ++c) {
                sum = std::uint16_t(sum + values[r * side + c]);
                const std::uint16_t height = wide ? sum : sum & 0xff;
                ground.heights[(row + r) * width + column + c] = float(height) * heightStep;
            }
        }

        bytes.resize(patch * patch * 2);
        if (!inflate((*tilePatches)[i], bytes))
            return damaged("a patch of tiles can't be unpacked");
        for (std::size_t n = 0; n < patch * patch; ++n) {
            const std::uint16_t tile = little16(bytes, n * 2) & tileBits;
            if ((tile & PlayfieldGround::TileMask) >= textureCount)
                return damaged("a tile has no texture");
            ground.tiles[(row + n / patch) * across + column + n % patch] = tile;
        }
    }
    return ground;
}

std::optional<std::span<const std::byte>> findGroundImage(std::span<const std::byte> record,
                                                          std::string &error)
{
    // Most records have the texture's name before the image.
    for (const std::size_t offset : {RecordHeaderSize, RecordHeaderSize + TextureNameSize}) {
        const Bytes file = record.subspan(std::min(offset, record.size()));
        const auto startsWith = [&](Bytes mark) {
            return file.size() >= mark.size() && std::ranges::equal(file.first(mark.size()), mark);
        };
        if (startsWith(JpegMark) || startsWith(PngMark))
            return file;
    }
    error = "the ground texture has no JPEG or PNG image";
    return std::nullopt;
}

float groundHeightAt(const PlayfieldGround &ground, float x, float z)
{
    const float column = std::clamp(x / ground.cellSize, 0.0f, float(ground.cellsAcross));
    const float row = std::clamp(z / ground.cellSize, 0.0f, float(ground.cellsDown));
    const auto west = std::min(std::uint32_t(column), ground.cellsAcross - 1);
    const auto south = std::min(std::uint32_t(row), ground.cellsDown - 1);
    const float east = column - float(west);
    const float north = row - float(south);
    const auto height = [&ground](std::uint32_t c, std::uint32_t r) {
        return ground.heights[std::size_t(r) * ground.gridWidth + c];
    };
    const float southEast = height(west + 1, south);
    const float northWest = height(west, south + 1);
    if (east + north < 1) {
        const float corner = height(west, south);
        return corner + (southEast - corner) * east + (northWest - corner) * north;
    }
    const float corner = height(west + 1, south + 1);
    return corner + (northWest - corner) * (1 - east) + (southEast - corner) * (1 - north);
}

std::vector<std::uint8_t> findCooledLava(const PlayfieldGround &ground)
{
    // Found by looking through every reddish ground texture. Seen by eye, not measured.
    const auto shareOf = [](std::uint16_t texture) -> std::uint8_t {
        switch (texture) {
        case 476:
        case 477:
        case 478:
        case 479:
            return 255;
        case 521: // from here on beside grey stone
        case 523:
            return 220;
        case 519:
        case 520:
        case 522:
            return 130;
        case 518:
            return 30;
        case 536: // and beside black rock
        case 538:
            return 150;
        case 534:
        case 535:
        case 537:
            return 100;
        default:
            return 0;
        }
    };
    std::vector<std::uint8_t> shares(ground.tiles.size());
    std::ranges::transform(ground.tiles, shares.begin(), [&](std::uint16_t tile) {
        return shareOf(ground.tileTextures[tile & PlayfieldGround::TileMask]);
    });
    if (std::ranges::all_of(shares, [](std::uint8_t share) { return share == 0; }))
        shares.clear();
    return shares;
}

} // namespace neweden
