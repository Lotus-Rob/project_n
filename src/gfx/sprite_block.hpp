#pragma once

/// @file
/// @ingroup gfx
/// What a sprite writes onto its atlas page. Pure, tested without a device.

#include "core/error.hpp"
#include "core/manifest.hpp"
#include "core/types.hpp"

#include <cstddef>
#include <expected>
#include <span>

namespace gfx {

/// R8G8B8A8.
inline constexpr std::size_t BYTES_PER_TEXEL = 4;

/// D3D12 wants a texture upload's offset into its buffer to be a multiple of this.
inline constexpr std::size_t UPLOAD_ALIGNMENT = 512;

/// A rectangle of texels on an atlas page.
struct SpriteBlock {
    /// Its left edge.
    u32 x = 0;
    /// Its top edge.
    u32 y = 0;
    /// Its width.
    u32 width = 0;
    /// Its height.
    u32 height = 0;
};

/// The texels of its page that `sprite` writes: its image and `edge` texels around it (core::Manifest::Edge()),
/// so that the lower mips and filtering find its own colour past its edges, not an empty page.
[[nodiscard]] SpriteBlock BlockOf(const core::SpriteInfo& sprite, u32 edge);

/// The texels of its page that `sprite`'s distance field fills: its region and core::FIELD_REACH_TEXELS around it, which is
/// what gfx::DistanceField() makes, whatever the manifest's gutter. A wider gutter's rest keeps the field's clear.
[[nodiscard]] SpriteBlock FieldBlockOf(const core::SpriteInfo& sprite);

/// Where a sprite's upload puts its parts: its colour block, then its field from the next UPLOAD_ALIGNMENT bytes.
struct SpriteUpload {
    /// Where the field starts in the transfer buffer.
    u32 fieldOffset = 0;
    /// The buffer's whole size.
    u32 bytes = 0;
};

/// The upload of `colour` (BYTES_PER_TEXEL a texel) and `field` (a byte a texel), worked in u64; refused past a u32.
[[nodiscard]] std::expected<SpriteUpload, core::Error> SpriteUploadOf(const SpriteBlock& colour, const SpriteBlock& field);

/// Writes BlockOf(sprite, edge) into `destination`, row after row without gaps, from the sprite's image
/// `pixels`, whose rows start `pitch` bytes apart, repeating the image's edges out to the block's.
/// `destination` holds exactly the block.
void WriteBlock(
    const core::SpriteInfo& sprite,
    u32 edge,
    std::span<const std::byte> pixels,
    std::size_t pitch,
    std::span<std::byte> destination
);

} // namespace gfx
