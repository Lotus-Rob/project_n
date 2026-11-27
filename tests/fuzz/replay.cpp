// The replay reader (core::Replay::StartPlaying): a replay file is untrusted, so any bytes are refused or
// played, never a crash. An input's first byte picks how the rest is read: odd, as the whole file (the header's
// checks and a build that differs); even, as the bytes after the header, which this build's is put in front of,
// since a header names the build that recorded it and a corpus file can't keep this one. Seeded with a short
// recording holding every kind of field, and a header of another build; to regenerate the first after a format
// change, take a recording of this build and cut off its header (the format, then three length-prefixed
// strings), keep the bytes from the data hash on, and put a 0 byte before them.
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
const std::vector<std::byte>& Header() {
#pragma clang diagnostic push
// Built once for the process, whose end frees it anyway.
#pragma clang diagnostic ignored "-Wexit-time-destructors"
    static const std::vector<std::byte> header = [] {
        constexpr std::size_t AFTER_HEADER = 4 * sizeof(u64); // the data hash, start size, tick count and hash count
        core::Replay recording;
        recording.StartRecording({});
        std::vector<std::byte> bytes = recording.FinishRecording();
        bytes.resize(bytes.size() - AFTER_HEADER);
        return bytes;
    }();
#pragma clang diagnostic pop
    return header;
}

} // namespace

// Declared first: libFuzzer ships no header for it, and -Wmissing-prototypes requires one.
extern "C" i32 LLVMFuzzerTestOneInput(const u8* data, std::size_t size);

extern "C" i32 LLVMFuzzerTestOneInput(const u8* data, std::size_t size) {
    if (size == 0) {
        return 0;
    }
    const std::vector<std::byte> input = Bytes(data, size);
    const bool raw = (std::to_integer<u8>(input.front()) & 1) != 0;
    std::vector<std::byte> bytes = raw ? std::vector<std::byte>{} : Header();
    bytes.insert(bytes.end(), input.begin() + 1, input.end());
    core::Replay replay;
    if (replay.StartPlaying(std::move(bytes)).has_value()) {
        while (!replay.AtEnd()) {
            static_cast<void>(replay.Next());
        }
    }
    return 0;
}
