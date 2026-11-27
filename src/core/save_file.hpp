#pragma once

/// @file
/// @ingroup core
/// Save files on disk: a state's bytes, compressed with Zstandard behind a short
/// header with their checksum, written so that a crash or a power loss never leaves a broken save, and read back with every
/// size checked, since a file on disk is untrusted.

#include "core/save_outcome.hpp"
#include "core/types.hpp"

#include <cstddef>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace core {

/// The file format's version: the header and compression around a state's bytes. The state's own
/// format carries its own versions. 2: Zstandard replaced LZ4, whose files (version 1) are refused, not read.
inline constexpr u32 SAVE_FILE_VERSION = 2;
/// The largest state a save file holds, uncompressed: far beyond any state the game builds, and
/// within what Zstandard compresses in one frame.
inline constexpr std::size_t MAX_SAVE_BYTES = std::size_t{ 1 } << 30U;

/// Whether a write keeps the save it replaces.
enum class Backup : u8 {
    Keep, ///< The previous save stays beside the slot as BackupOf(slot).
    None, ///< The previous save is replaced and not kept: for a file that is one specific recording.
};

/// Why a save wasn't written: the kind the player is told and the log's full reason.
struct SaveFileError {
    SaveFailure kind = SaveFailure::Other; ///< What the player is told.
    std::string message;                   ///< What failed and why, for the log.
};

/// The slot's backup: its path with `.bak` appended, where the save before the last one is kept.
[[nodiscard]] std::filesystem::path BackupOf(const std::filesystem::path& slot);

/// The kind of write failure an error code stands for: a full disk, a folder or file the game
/// may not write, or anything else. Compared by condition, so Win32 codes map as POSIX ones do.
[[nodiscard]] SaveFailure SaveFailureOf(std::error_code error);

/// Writes `state` (at most MAX_SAVE_BYTES) compressed to `path`, creating its folder. Once it
/// returns, the save survives a crash and a power loss: the bytes go to a temporary file beside
/// `path` and are flushed to the disk, the previous save at `path` is renamed to BackupOf(path),
/// the temporary file is renamed to `path`, and the folder is flushed. A crash between the renames
/// leaves the backup and no slot. With Backup::None the first rename is skipped: the temporary file
/// replaces `path` and no backup is made. The temporary file is removed on every failure, and the
/// previous save is kept except in two cases: the final rename failing after the backup rename (no
/// slot, the previous save only at BackupOf(path), which Saves::Read recovers), and the folder's flush
/// failing after the new save is in place (reported as a failure although the slot holds the new save).
[[nodiscard]] std::expected<void, SaveFileError> WriteSaveFile(
    const std::filesystem::path& path,
    std::span<const std::byte> state,
    Backup backup = Backup::Keep
);

/// Reads the state saved at `path`. A missing file is refused as NoSave, a save of another
/// SAVE_FILE_VERSION as OtherVersion, and everything else (an unreadable file, a wrong header, sizes
/// that don't add up, bytes that don't decompress to exactly the size and checksum recorded) as Damaged.
[[nodiscard]] std::expected<std::vector<std::byte>, LoadRefusal> ReadSaveFile(const std::filesystem::path& path);

} // namespace core
