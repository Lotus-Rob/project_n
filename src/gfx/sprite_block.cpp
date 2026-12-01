#include "gfx/sprite_block.hpp"

#include "core/cxx23.hpp" // IWYU pragma: keep

namespace gfx {

SpriteBlock BlockOf(const core::SpriteInfo& sprite, u32 edge) {
    return {
        .x = sprite.x - edge, .y = sprite.y - edge, .width = sprite.width + (2 * edge), .height = sprite.height + (2 * edge)
    };
}

std::expected<SpriteUpload, core::Error> SpriteUploadOf(const SpriteBlock& colour, const SpriteBlock& field) {
    constexpr u64 LIMIT = std::numeric_limits<u32>::max();
    // Each product is bounded before it is multiplied further: two u32 sides fit a u64, but not once scaled by the texel size.
    const u64 colourTexels = u64{ colour.width } * colour.height;
    const u64 fieldBytes = u64{ field.width } * field.height;
    if (colourTexels > LIMIT / BYTES_PER_TEXEL || fieldBytes > LIMIT) {
        return std::unexpected{ core::Error{ std::format(
            "an upload of {}x{} colour and {}x{} field texels, past what a u32 counts of bytes",
            colour.width,
            colour.height,
            field.width,
            field.height
        ) } };
    }
    const u64 colourBytes = colourTexels * BYTES_PER_TEXEL;
    const u64 fieldOffset = (colourBytes + UPLOAD_ALIGNMENT - 1) / UPLOAD_ALIGNMENT * UPLOAD_ALIGNMENT;
    const u64 bytes = fieldOffset + fieldBytes;
    if (bytes > LIMIT) {
        return std::unexpected{ core::Error{ std::format("an upload of {} bytes, past what a u32 counts", bytes) } };
    }
    return SpriteUpload{ .fieldOffset = static_cast<u32>(fieldOffset), .bytes = static_cast<u32>(bytes) };
}

void WriteBlock(
    const core::SpriteInfo& sprite,
    u32 edge,
    std::span<const std::byte> pixels,
    std::size_t pitch,
    std::span<std::byte> destination
) {
    const std::size_t edgeBytes = std::size_t{ edge } * BYTES_PER_TEXEL;
    const std::size_t row = sprite.width * BYTES_PER_TEXEL;
    const std::size_t blockRow = row + (2 * edgeBytes);
    const std::size_t lastLine = sprite.height - std::size_t{ 1 };
    for (std::size_t line = 0; line < lastLine + 1 + (2 * std::size_t{ edge }); ++line) {
        const std::size_t sourceLine = line < edge ? 0 : std::min(line - edge, lastLine);
        const std::span<const std::byte> source = pixels.subspan(sourceLine * pitch, row);
        const std::span<std::byte> target = destination.subspan(line * blockRow, blockRow);
        for (std::size_t offset = 0; offset < edgeBytes; offset += BYTES_PER_TEXEL) {
            std::ranges::copy(source.first(BYTES_PER_TEXEL), target.subspan(offset).begin());
            std::ranges::copy(source.last(BYTES_PER_TEXEL), target.subspan(edgeBytes + row + offset).begin());
        }
        std::ranges::copy(source, target.subspan(edgeBytes).begin());
    }
}

SpriteBlock FieldBlockOf(const core::SpriteInfo& sprite) {
    return BlockOf(sprite, core::FIELD_REACH_TEXELS);
}

} // namespace gfx
