// The replay reader (core::Replay::StartPlaying): a replay file is untrusted, so any bytes are refused or
// played, never a crash. Its input is a replay's bytes after the header: the header names the build that recorded it,
// which a corpus file can't keep, so this build's is put before every input. Seeded with a short recording holding
// every kind of field; when the replay format changes, regenerate the seed from a recording of this build: the bytes
// after its header (core::Replay's format 6: the format, then three length-prefixed strings), the
// data hash and on.
#include "core/replay.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep

namespace {

std::vector<std::byte> Bytes(const u8* data, std::size_t size) {
#pragma clang diagnostic push
// libFuzzer hands its input over as a pointer and a size: nothing can check them.
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-container"
    const std::span<const u8> input{ data, size };
#pragma clang diagnostic pop
    std::vector<std::byte> bytes(size);
    std::ranges::transform(input, bytes.begin(), [](u8 byte) { return std::byte{ byte }; });
    return bytes;
}

/// The bytes of a replay up to its data hash, as this build writes them.
std::vector<std::byte> Header() {
    constexpr std::size_t AFTER_HEADER = 4 * sizeof(u64); // the data hash, start size, tick count and hash count
    core::Replay recording;
    recording.StartRecording({});
    std::vector<std::byte> bytes = recording.FinishRecording();
    bytes.resize(bytes.size() - AFTER_HEADER);
    return bytes;
}

} // namespace

// Declared first: libFuzzer ships no header for it, and -Wmissing-prototypes requires one.
extern "C" i32 LLVMFuzzerTestOneInput(const u8* data, std::size_t size);

extern "C" i32 LLVMFuzzerTestOneInput(const u8* data, std::size_t size) {
    std::vector<std::byte> bytes = Header();
    const std::vector<std::byte> body = Bytes(data, size);
    bytes.insert(bytes.end(), body.begin(), body.end());
    core::Replay replay;
    if (replay.StartPlaying(std::move(bytes)).has_value()) {
        while (!replay.AtEnd()) {
            static_cast<void>(replay.Next());
        }
    }
    return 0;
}
