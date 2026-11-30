#include "gfx/internal/features/quad_indices.hpp"

#include "gfx/internal/features/meshes.hpp"

namespace gfx::internal {

namespace {

// Records filling `indices` with the indices of `quads` quads in `copy`; false when its transfer buffer can't be made or
// mapped.
bool UploadQuadIndices(SDL_GPUDevice* device, SDL_GPUCopyPass* copy, SDL_GPUBuffer* indices, u32 quads) {
    constexpr std::array<u32, QUAD_INDICES> QUAD_CORNERS{ { 0, 1, 2, 2, 1, 3 } }; // two triangles, both clockwise on screen
    std::vector<u32> values(static_cast<std::size_t>(quads) * QUAD_INDICES);
    for (std::size_t index = 0; index < values.size(); ++index) {
        values[index] = static_cast<u32>(((index / QUAD_INDICES) * QUAD_VERTICES) + QUAD_CORNERS.at(index % QUAD_INDICES));
    }
    SDL_GPUTransferBufferCreateInfo info{};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    info.size = static_cast<u32>(values.size() * sizeof(u32));
    // Released once recorded: SDL keeps it until the copy has run.
    const Gpu<SDL_GPUTransferBuffer> transfer{ SDL_CreateGPUTransferBuffer(device, &info), { device } };
    return transfer != nullptr &&
           CopyToBuffer(device, copy, transfer.get(), indices, std::as_bytes(std::span{ values }), false);
}

} // namespace

std::expected<QuadIndexBuffer, core::Error> QuadIndexBuffer::Create(SDL_GPUDevice* device, u32 quads, std::string_view name) {
    QuadIndexBuffer indices;
    indices.m_device = device;
    indices.m_name = name;
    indices.m_quads = quads;
    indices.m_buffer = CreateMeshBuffer(
        device,
        SDL_GPU_BUFFERUSAGE_INDEX,
        quads * QUAD_INDICES * static_cast<u32>(sizeof(u32)),
        std::format("{} quad indices", name).c_str()
    );
    if (indices.m_buffer == nullptr) {
        return std::unexpected{ core::Error{ std::format("the {} quad indices weren't created: {}", name, SDL_GetError()) } };
    }
    return indices;
}

std::expected<void, core::Error> QuadIndexBuffer::Upload(SDL_GPUCopyPass* copy) {
    if (m_filled.Holds(m_quads)) {
        return {};
    }
    if (!UploadQuadIndices(m_device, copy, m_buffer.get(), m_quads)) {
        return std::unexpected{ core::Error{
            std::format("the {} quad indices weren't uploaded: {}", m_name, SDL_GetError()) } };
    }
    m_filled.Recorded(m_quads);
    return {};
}

} // namespace gfx::internal
