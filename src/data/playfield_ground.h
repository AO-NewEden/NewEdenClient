// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace neweden {

namespace RecordType {
constexpr std::uint32_t Playfield = 1000001;
constexpr std::uint32_t Ground = 1000009;
constexpr std::uint32_t Names = 1000010; // a single one, with id 1
constexpr std::uint32_t Model = 1010001;
constexpr std::uint32_t LowDetailModel = 1010026; // with the same id as its Model
constexpr std::uint32_t ObjectTexture = 1010004;
constexpr std::uint32_t GroundTexture = 1010006;
} // namespace RecordType

// The ground of an outdoor playfield: a grid of heights, and one textured tile in every cell.
//
// Column c, row r of the grid is at x = c * cellSize, z = r * cellSize. The grid is padded, so only
// the first cellsAcross by cellsDown cells belong to the playfield.
struct PlayfieldGround
{
    // A cell's value in tiles: which entry of tileTextures it shows, and how that is turned.
    static constexpr std::uint16_t TileMask = 0x3fff;
    static constexpr int TurnShift = 14;

    std::uint32_t cellsAcross = 0;
    std::uint32_t cellsDown = 0;
    float cellSize = 0;

    std::uint32_t gridWidth = 0; // heights in a row; one more than the cells
    std::uint32_t gridHeight = 0;
    std::vector<float> heights; // gridWidth * gridHeight, row by row
    std::vector<std::uint16_t> tiles; // (gridWidth - 1) * (gridHeight - 1), row by row
    std::vector<std::uint16_t> tileTextures; // ids of GroundTexture records
};

// The ground's height at a place, on the triangles that it's drawn with. Places outside are taken to
// the nearest edge.
float groundHeightAt(const PlayfieldGround &ground, float x, float z);

// These take a record's contents. They return nothing and set error if it's damaged.
std::optional<std::string> readPlayfieldName(std::span<const std::byte> record, std::string &error);
std::optional<PlayfieldGround> readPlayfieldGround(std::span<const std::byte> record,
                                                   std::string &error);

// The image file inside a GroundTexture record, for readImage(). It's part of the record, so keep
// that.
std::optional<std::span<const std::byte>> findGroundImage(std::span<const std::byte> record,
                                                          std::string &error);

// How much of each cell's picture is lava, from 0 to 255, in the order of tiles. Empty if the ground
// has none. The lava that things float on is a liquid instead.
std::vector<std::uint8_t> findCooledLava(const PlayfieldGround &ground);

// False for the small unnamed playfields, whose ground is stored in a way we can't read yet.
bool isKnownGroundFormat(std::span<const std::byte> record);

} // namespace neweden
