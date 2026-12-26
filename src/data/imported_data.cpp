// SPDX-License-Identifier: GPL-3.0-only
#include "imported_data.h"

#include <bit>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace neweden {

namespace {

// Raise it when anything here changes what is packed.
constexpr std::uint32_t Version = 1;

static_assert(std::endian::native == std::endian::little, "Lists are copied as they are in memory");

class Writer
{
public:
    Writer() { add(Version); }

    template<typename T>
    void add(const T &value)
    {
        static_assert(std::is_arithmetic_v<T>);
        copy(&value, sizeof value);
    }

    // How many there are, then all of them. T must be numbers without gaps between them.
    template<typename T>
    void addList(std::span<const T> values)
    {
        static_assert(std::is_trivially_copyable_v<T>);
        add(std::uint32_t(values.size()));
        copy(values.data(), values.size_bytes());
    }

    std::vector<std::byte> take() { return std::move(m_bytes); }

private:
    void copy(const void *from, std::size_t size)
    {
        const auto *bytes = static_cast<const std::byte *>(from);
        m_bytes.insert(m_bytes.end(), bytes, bytes + size);
    }

    std::vector<std::byte> m_bytes;
};

// After something is missing, all it reads is 0 and empty.
class Reader
{
public:
    explicit Reader(std::span<const std::byte> bytes) : m_bytes(bytes)
    {
        if (number<std::uint32_t>() != Version)
            m_failed = true;
    }

    template<typename T>
    T number()
    {
        T value{};
        copy(&value, sizeof value);
        return value;
    }

    template<typename T>
    std::vector<T> list()
    {
        static_assert(std::is_trivially_copyable_v<T>);
        const std::size_t count = number<std::uint32_t>();
        if (m_failed || count > m_bytes.size() / sizeof(T)) {
            m_failed = true;
            return {};
        }
        std::vector<T> values(count);
        copy(values.data(), count * sizeof(T));
        return values;
    }

    bool failed() const { return m_failed; }
    bool isAtEnd() const { return !m_failed && m_bytes.empty(); }

private:
    void copy(void *to, std::size_t size)
    {
        if (m_failed || size > m_bytes.size()) {
            m_failed = true;
            return;
        }
        if (size > 0)
            std::memcpy(to, m_bytes.data(), size);
        m_bytes = m_bytes.subspan(size);
    }

    std::span<const std::byte> m_bytes;
    bool m_failed = false;
};

// A corner of a shape: all of a vertex but its normal.
struct ShapeCorner
{
    std::array<float, 3> position{};
    std::array<float, 2> texturePlace{};
};
static_assert(sizeof(ShapeCorner) == 5 * sizeof(float));
static_assert(sizeof(WaterTriangle) == sizeof(std::uint32_t) + 9 * sizeof(float));

} // namespace

std::vector<std::byte> packGround(const PlayfieldGround &ground)
{
    Writer writer;
    writer.add(ground.cellsAcross);
    writer.add(ground.cellsDown);
    writer.add(ground.cellSize);
    writer.add(ground.gridWidth);
    writer.add(ground.gridHeight);
    writer.addList(std::span(ground.heights));
    writer.addList(std::span(ground.tiles));
    writer.addList(std::span(ground.tileTextures));
    return writer.take();
}

std::optional<PlayfieldGround> unpackGround(std::span<const std::byte> packed)
{
    Reader reader(packed);
    PlayfieldGround ground;
    ground.cellsAcross = reader.number<std::uint32_t>();
    ground.cellsDown = reader.number<std::uint32_t>();
    ground.cellSize = reader.number<float>();
    ground.gridWidth = reader.number<std::uint32_t>();
    ground.gridHeight = reader.number<std::uint32_t>();
    ground.heights = reader.list<float>();
    ground.tiles = reader.list<std::uint16_t>();
    ground.tileTextures = reader.list<std::uint16_t>();
    if (!reader.isAtEnd() || !(ground.cellSize > 0) || ground.gridWidth <= ground.cellsAcross
        || ground.gridHeight <= ground.cellsDown
        || ground.heights.size() != std::size_t(ground.gridWidth) * ground.gridHeight
        || ground.tiles.size() != std::size_t(ground.gridWidth - 1) * (ground.gridHeight - 1))
        return std::nullopt;
    for (const std::uint16_t tile : ground.tiles) {
        if ((tile & PlayfieldGround::TileMask) >= ground.tileTextures.size())
            return std::nullopt;
    }
    return ground;
}

std::vector<std::byte> packWater(std::span<const WaterTriangle> water)
{
    Writer writer;
    writer.addList(water);
    return writer.take();
}

std::optional<std::vector<WaterTriangle>> unpackWater(std::span<const std::byte> packed)
{
    Reader reader(packed);
    auto water = reader.list<WaterTriangle>();
    if (!reader.isAtEnd())
        return std::nullopt;
    return water;
}

std::vector<std::byte> packShape(const Model &model)
{
    Writer writer;
    writer.add(std::uint32_t(model.materials.size()));
    for (const Model::Material &material : model.materials) {
        writer.add(material.opacity);
        writer.add(std::uint8_t(material.blend));
        writer.add(material.cutoff);
        writer.add(material.twoSided);
        writer.add(material.hidesWhatIsBehind);
        writer.add(material.alphaIsLight);
        writer.add(material.rustyPipe);
        writer.addList(std::span(material.textures));
    }
    writer.add(std::uint32_t(model.parts.size()));
    for (const Model::Part &part : model.parts) {
        writer.add(part.number);
        writer.add(std::uint32_t(part.material));
        writer.add(part.isSeparate);
        writer.add(part.isOneSided);
        std::vector<ShapeCorner> corners;
        corners.reserve(part.vertices.size());
        for (const Model::Vertex &vertex : part.vertices)
            corners.push_back({vertex.position, vertex.texturePlace});
        writer.addList(std::span<const ShapeCorner>(corners));
        writer.addList(std::span(part.corners));
    }
    return writer.take();
}

std::optional<Model> unpackShape(std::span<const std::byte> packed)
{
    Reader reader(packed);
    const auto flag = [&reader] { return reader.number<std::uint8_t>() != 0; };
    Model model;
    const auto materials = reader.number<std::uint32_t>();
    for (std::uint32_t i = 0; i < materials && !reader.failed(); ++i) {
        Model::Material &material = model.materials.emplace_back();
        material.opacity = reader.number<float>();
        const auto blend = reader.number<std::uint8_t>();
        if (blend > std::uint8_t(Model::Blend::Add))
            return std::nullopt;
        material.blend = Model::Blend(blend);
        material.cutoff = reader.number<std::uint8_t>();
        material.twoSided = flag();
        material.hidesWhatIsBehind = flag();
        material.alphaIsLight = flag();
        material.rustyPipe = flag();
        material.textures = reader.list<std::uint32_t>();
    }
    const auto parts = reader.number<std::uint32_t>();
    for (std::uint32_t i = 0; i < parts && !reader.failed(); ++i) {
        Model::Part &part = model.parts.emplace_back();
        part.number = reader.number<std::uint32_t>();
        part.material = reader.number<std::uint32_t>();
        part.isSeparate = flag();
        part.isOneSided = flag();
        for (const ShapeCorner &corner : reader.list<ShapeCorner>())
            part.vertices.push_back({corner.position, {}, corner.texturePlace});
        part.corners = reader.list<std::uint16_t>();
        for (const std::uint16_t corner : part.corners) {
            if (corner >= part.vertices.size())
                return std::nullopt;
        }
    }
    if (!reader.isAtEnd())
        return std::nullopt;
    return model;
}

} // namespace neweden
