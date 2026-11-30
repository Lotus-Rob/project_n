#pragma once

/// @file
/// @ingroup gfx
/// The index buffer every quad pipeline shares the shape of: two triangles over a quad's four corners.

#include "core/error.hpp"
#include "core/types.hpp"
#include "gfx/internal/gpu.hpp"
#include "gfx/mesh_vertex.hpp"
#include "gfx/uploads.hpp"

#include <SDL3/SDL.h>

#include <expected>
#include <string>
#include <string_view>

namespace gfx::internal {

/// The indices of a quad: two triangles over its QUAD_VERTICES corners, both clockwise on screen.
inline constexpr u32 QUAD_INDICES = 6;

/// An index buffer of QUAD_INDICES indices for each of its quads, QUAD_VERTICES vertices apart, filled once: the fill
/// counts only once its command buffer is submitted, so a cancelled or failed first frame fills it again.
class QuadIndexBuffer {
public:
    /// A buffer for `quads` quads, named "`name` quad indices" for graphics debuggers, or why it couldn't be made.
    [[nodiscard]] static std::expected<QuadIndexBuffer, core::Error> Create(
        SDL_GPUDevice* device,
        u32 quads,
        std::string_view name
    );

    /// Records filling it in `copy`, unless a submitted frame already did.
    [[nodiscard]] std::expected<void, core::Error> Upload(SDL_GPUCopyPass* copy);

    /// The command buffer of the last Upload() was `submitted`, or failed to be.
    void Submitted(bool submitted) {
        m_filled.Submitted(submitted);
    }

    /// Its binding for SDL_BindGPUIndexBuffer.
    [[nodiscard]] SDL_GPUBufferBinding Binding() const {
        return { .buffer = m_buffer.get(), .offset = 0 };
    }

private:
    SDL_GPUDevice* m_device = nullptr;
    std::string m_name;
    Gpu<SDL_GPUBuffer> m_buffer = nullptr;
    u32 m_quads = 0;
    HeldUpload<u32> m_filled{}; // keyed on the quad count the buffer was filled for
};

} // namespace gfx::internal
