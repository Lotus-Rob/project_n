#include "core/save_file.hpp"

#include "core/archive.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/log.hpp"
#include "core/path_text.hpp"
#include "core/profile.hpp"

#include <zstd.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace core {

namespace {

constexpr u64 MAGIC = 0x0045'5641'535f'4e50ULL; // "PN_SAVE\0" as little-endian bytes
/// Level 1: on the shipped world's three-month save it was smaller than level 3 and a third faster, and level 9 saved
/// another 16% only at four times the time, which a save on a frozen tick doesn't spend.
constexpr i32 COMPRESSION_LEVEL = 1;
/// Zstandard's most extreme ratio: a block of one repeated byte takes 4 bytes and stands for 128 KiB.
constexpr u64 MAX_RATIO = 32'768;
constexpr std::size_t HEADER_BYTES = sizeof(u64) + sizeof(u32) + (3 * sizeof(u64));

/// The stream takes chars: the one place bytes become chars.
char* WritableChars(std::span<std::byte> bytes) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): char APIs write bytes; chars may alias any object
    return reinterpret_cast<char*>(bytes.data());
}

std::string FileMessage(std::string_view what, const std::filesystem::path& path, std::string_view why) {
    return std::format("{} {}: {}", what, PathText(path), why);
}

SaveFileError WriteFailure(std::string_view what, const std::filesystem::path& path, std::error_code error) {
    return { .kind = SaveFailureOf(error), .message = FileMessage(what, path, error.message()) };
}

LoadRefusal Refusal(LoadFailure kind, std::string_view what, const std::filesystem::path& path, std::string_view why) {
    return { .kind = kind, .message = FileMessage(what, path, why) };
}

#ifdef _WIN32
std::error_code LastError() {
    return { static_cast<i32>(GetLastError()), std::system_category() };
}

/// Renames `source` to `target`, replacing a file there, and returns once the move is on the disk.
std::error_code Rename(const std::filesystem::path& source, const std::filesystem::path& target) {
    if (MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0) {
        return LastError();
    }
    return {};
}

/// Writes `bytes` to a new file at `path` and flushes it to the disk before returning.
std::expected<void, SaveFileError> WriteDurably(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return std::unexpected{ WriteFailure("couldn't create", path, LastError()) };
    }
    std::error_code failure;
    std::string_view step;
    while (!bytes.empty()) {
        const auto chunk = static_cast<DWORD>(std::min<std::size_t>(bytes.size(), std::size_t{ 1 } << 30U));
        DWORD written = 0;
        if (WriteFile(file, bytes.data(), chunk, &written, nullptr) == 0) {
            failure = LastError();
            step = "couldn't write";
            break;
        }
        if (written == 0) {
            failure = std::make_error_code(std::errc::io_error);
            step = "couldn't write";
            break;
        }
        bytes = bytes.subspan(written);
    }
    if (!failure && FlushFileBuffers(file) == 0) {
        failure = LastError();
        step = "couldn't flush";
    }
    if (CloseHandle(file) == 0 && !failure) {
        failure = LastError();
        step = "couldn't close";
    }
    if (failure) {
        return std::unexpected{ WriteFailure(step, path, failure) };
    }
    return {};
}
#else
std::error_code LastError() {
    return { errno, std::generic_category() };
}

/// Flushes a file or folder to the disk. macOS's fsync only reaches the drive's cache, so it asks for a full flush
/// first and falls back to fsync where the filesystem can't.
bool Flush(i32 descriptor) {
#ifdef __APPLE__
    if (fcntl(descriptor, F_FULLFSYNC) == 0) {
        return true;
    }
#endif
    return fsync(descriptor) == 0;
}

/// Renames `source` to `target`, replacing a file there.
std::error_code Rename(const std::filesystem::path& source, const std::filesystem::path& target) {
    std::error_code error;
    std::filesystem::rename(source, target, error);
    return error;
}

/// Writes `bytes` to a new file at `path` and flushes it to the disk before returning.
std::expected<void, SaveFileError> WriteDurably(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    constexpr mode_t FILE_MODE = 0644;
    const i32 file = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, FILE_MODE);
    if (file < 0) {
        return std::unexpected{ WriteFailure("couldn't create", path, LastError()) };
    }
    std::error_code failure;
    std::string_view step;
    while (!bytes.empty()) {
        const ssize_t written = write(file, bytes.data(), bytes.size());
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            failure = LastError();
            step = "couldn't write";
            break;
        }
        if (written == 0) {
            failure = std::make_error_code(std::errc::io_error);
            step = "couldn't write";
            break;
        }
        bytes = bytes.subspan(static_cast<std::size_t>(written));
    }
    if (!failure && !Flush(file)) {
        failure = LastError();
        step = "couldn't flush";
    }
    if (close(file) != 0 && !failure) {
        failure = LastError();
        step = "couldn't close";
    }
    if (failure) {
        return std::unexpected{ WriteFailure(step, path, failure) };
    }
    return {};
}

/// Flushes a folder's entries (a rename or a new folder in it) to the disk. A filesystem that can't flush a folder is
/// no failure; any other failure is logged, since the save itself is already in place.
void FlushFolder(const std::filesystem::path& folder) {
    const i32 handle = open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (handle < 0) {
        PN_LOG_WARNING("couldn't flush the folder {}: {}", PathText(folder), LastError().message());
        return;
    }
    const bool flushed = Flush(handle);
    const std::error_code failure = flushed ? std::error_code{} : LastError();
    close(handle);
    if (!failure) {
        return;
    }
    const bool unsupported = failure == std::errc::invalid_argument || failure == std::errc::not_supported ||
                             failure == std::errc::operation_not_supported || failure == std::errc::function_not_supported;
    if (!unsupported) {
        PN_LOG_WARNING("couldn't flush the folder {}: {}", PathText(folder), failure.message());
    }
}
#endif

/// Zstandard's frames are written without a checksum, and a flipped bit inside a literal would decompress all the same.
u64 Checksum(std::span<const std::byte> bytes) {
    Hasher hasher;
    std::size_t offset = 0;
    for (; offset + sizeof(u64) <= bytes.size(); offset += sizeof(u64)) {
        std::array<std::byte, sizeof(u64)> word{};
        std::ranges::copy(bytes.subspan(offset, sizeof(u64)), word.begin());
        hasher(std::bit_cast<u64>(word));
    }
    for (; offset < bytes.size(); ++offset) {
        hasher(bytes[offset]);
    }
    return hasher.Value();
}

} // namespace

std::filesystem::path BackupOf(const std::filesystem::path& slot) {
    std::filesystem::path backup = slot;
    backup += ".bak";
    return backup;
}

SaveFailure SaveFailureOf(std::error_code error) {
    const std::error_condition condition = error.default_error_condition();
    if (condition == std::errc::no_space_on_device) {
        return SaveFailure::DiskFull;
    }
    if (condition == std::errc::permission_denied || condition == std::errc::operation_not_permitted ||
        condition == std::errc::read_only_file_system) {
        return SaveFailure::NotAllowed;
    }
    return SaveFailure::Other;
}

namespace {

/// `path` itself, or what the symlinks at it lead to (a dangling one too): a write renames over the file, so it
/// must land at the target to leave the link in place. After MAX_LINKS hops (a loop) the last link is returned, and the
/// write replaces that link with the file.
std::filesystem::path ThroughLinks(std::filesystem::path path) {
    constexpr i32 MAX_LINKS = 16;
    std::error_code error;
    for (i32 followed = 0; followed < MAX_LINKS && std::filesystem::is_symlink(path, error); ++followed) {
        const std::filesystem::path target = std::filesystem::read_symlink(path, error);
        if (error) {
            break;
        }
        path = target.is_absolute() ? target : path.parent_path() / target;
    }
    return path;
}

std::expected<void, SaveFileError> WriteFileAt(
    const std::filesystem::path& path,
    std::span<const std::byte> bytes,
    Backup backup
) {
    PN_PROFILE_ZONE();
    std::error_code error;
    const std::filesystem::path folder = path.parent_path();
#ifndef _WIN32
    // Each folder this write creates has its entry in its parent flushed once they exist.
    std::vector<std::filesystem::path> created;
    for (std::filesystem::path made = folder; !made.empty() && !std::filesystem::exists(made, error);
         made = made.parent_path()) {
        created.push_back(made);
    }
#endif
    std::filesystem::create_directories(folder, error);
    if (error) {
        return std::unexpected{ WriteFailure("couldn't create the folder for", path, error) };
    }
#ifndef _WIN32
    for (const std::filesystem::path& made : created) {
        FlushFolder(made.parent_path().empty() ? std::filesystem::path{ "." } : made.parent_path());
    }
#endif
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    const auto fail = [&temporary](SaveFileError failure) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return std::unexpected{ std::move(failure) };
    };
    if (const auto written = WriteDurably(temporary, bytes); !written) {
        return fail(written.error());
    }
    // Only a regular file is kept as a backup: whatever else sits at `path` is left for the final rename to refuse.
    bool keptBackup = false;
    if (backup == Backup::Keep && std::filesystem::is_regular_file(path, error)) {
        error = Rename(path, BackupOf(path));
        if (error) {
            return fail(WriteFailure("couldn't keep the backup of", path, error));
        }
        keptBackup = true;
    }
    error = Rename(temporary, path);
    if (error) {
        if (keptBackup) {
            // Best effort: with `path` back, the previous file stays where it was.
            std::ignore = Rename(BackupOf(path), path);
        }
        return fail(WriteFailure("couldn't replace", path, error));
    }
#ifndef _WIN32
    FlushFolder(folder.empty() ? std::filesystem::path{ "." } : folder);
#endif
    return {};
}

} // namespace

std::expected<void, SaveFileError> WriteFileDurably(
    const std::filesystem::path& path,
    std::span<const std::byte> bytes,
    Backup backup
) {
    return WriteFileAt(ThroughLinks(path), bytes, backup);
}

std::expected<void, SaveFileError> WriteSaveFile(
    const std::filesystem::path& path,
    std::span<const std::byte> state,
    Backup backup
) {
    PN_PROFILE_ZONE();
    if (state.size() > MAX_SAVE_BYTES) {
        return std::unexpected{ SaveFileError{
            .message = FileMessage("couldn't save", path, std::format("{} bytes is over the limit", state.size())) } };
    }
    std::vector<std::byte> compressed(ZSTD_compressBound(state.size()));
    const std::size_t count =
        ZSTD_compress(compressed.data(), compressed.size(), state.data(), state.size(), COMPRESSION_LEVEL);
    if (ZSTD_isError(count) != 0U) {
        return std::unexpected{ SaveFileError{
            .message = FileMessage("couldn't save", path, std::format("Zstandard failed: {}", ZSTD_getErrorName(count))) } };
    }
    compressed.resize(count);
    std::vector<std::byte> file;
    file.reserve(HEADER_BYTES + compressed.size());
    Writer header{ file };
    header(MAGIC, SAVE_FILE_VERSION, u64{ state.size() }, u64{ compressed.size() }, Checksum(state));
    file.insert(file.end(), compressed.begin(), compressed.end());

    return WriteFileDurably(path, file, backup);
}

std::expected<std::vector<std::byte>, LoadRefusal> ReadSaveFile(const std::filesystem::path& path) {
    PN_PROFILE_ZONE();
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error) {
        const LoadFailure kind = error == std::errc::no_such_file_or_directory ? LoadFailure::NoSave : LoadFailure::Unreadable;
        return std::unexpected{ Refusal(kind, "couldn't read", path, error.message()) };
    }
    // Some platforms give a folder a size: it is there, but nothing a save can be read from.
    if (!std::filesystem::is_regular_file(path, error)) {
        return std::unexpected{ Refusal(LoadFailure::Unreadable, "couldn't read", path, "it is not a file") };
    }
    const u64 bound = ZSTD_compressBound(MAX_SAVE_BYTES);
    if (size < HEADER_BYTES || size > HEADER_BYTES + bound) {
        return std::unexpected{ Refusal(LoadFailure::Damaged, "not a save file:", path, std::format("{} bytes", size)) };
    }
    std::vector<std::byte> file(static_cast<std::size_t>(size));
    {
        std::ifstream input{ path, std::ios::binary };
        input.read(WritableChars(file), static_cast<std::streamsize>(file.size()));
        if (!input) {
            return std::unexpected{ Refusal(LoadFailure::Unreadable, "couldn't read", path, "the read failed") };
        }
    }

    Reader header{ file };
    u64 magic = 0;
    u32 version = 0;
    u64 stateBytes = 0;
    u64 compressedBytes = 0;
    u64 checksum = 0;
    header(magic, version, stateBytes, compressedBytes, checksum);
    if (magic != MAGIC) {
        return std::unexpected{ Refusal(LoadFailure::Damaged, "not a save file:", path, "its header is wrong") };
    }
    if (version != SAVE_FILE_VERSION) {
        return std::unexpected{ Refusal(
            LoadFailure::OtherVersion,
            "can't read",
            path,
            std::format("its format is version {}, not {}", version, SAVE_FILE_VERSION)
        ) };
    }
    // Zstandard expands at most MAX_RATIO to 1, so a larger claim can't be real: refused before allocating it.
    if (stateBytes > MAX_SAVE_BYTES || compressedBytes != size - HEADER_BYTES || compressedBytes == 0 ||
        stateBytes > compressedBytes * MAX_RATIO) {
        return std::unexpected{ Refusal(LoadFailure::Damaged, "a broken save file:", path, "its sizes don't add up") };
    }
    const std::span<const std::byte> body = std::span<const std::byte>{ file }.subspan(HEADER_BYTES);
    // The frame states its own content size: a body that isn't a frame, or one holding another size than the header
    // claims, is refused before a state that large is allocated for it (the ratio alone allows a small file 1 GiB).
    if (ZSTD_getFrameContentSize(body.data(), body.size()) != stateBytes) {
        return std::unexpected{ Refusal(LoadFailure::Damaged, "a broken save file:", path, "its contents don't decompress") };
    }
    std::vector<std::byte> state(static_cast<std::size_t>(stateBytes));
    const std::size_t decompressed = ZSTD_decompress(state.data(), state.size(), body.data(), body.size());
    if (ZSTD_isError(decompressed) != 0U || decompressed != stateBytes) {
        return std::unexpected{ Refusal(LoadFailure::Damaged, "a broken save file:", path, "its contents don't decompress") };
    }
    if (Checksum(state) != checksum) {
        return std::unexpected{ Refusal(LoadFailure::Damaged, "a broken save file:", path, "its checksum doesn't match") };
    }
    return state;
}

} // namespace core
