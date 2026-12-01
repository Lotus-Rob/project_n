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

/// Whether a write keeps the file it replaces.
enum class Backup : u8 {
    Keep, ///< The previous file stays beside the slot as BackupOf(slot).
    None, ///< The previous file is replaced and not kept: for a file that is one specific recording, or one always rewritten
          ///< whole, such as the settings.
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

/// Writes `bytes` to `path`, creating its folder. A symlink at `path` (dangling too; a relative target is read against
/// the link's folder) is written through: the file, its temporary file and its backup are at the target, and the link stays.
/// The bytes go to a temporary file beside `path` and are flushed to the disk, the previous file at `path` is renamed to
/// BackupOf(path), and the temporary file is renamed to `path`. A crash between the renames leaves the backup and no file at
/// `path`. With Backup::None the first rename is skipped: the temporary file replaces `path` and an existing backup stays. The
/// temporary file is removed on every failure.
///
/// What survives a power loss once it returns: on Linux and the other POSIX systems, the file (fsync) and
/// the folder holding the renames, and each folder a write created in its parent, are flushed
/// (a filesystem that can't flush a folder is taken as done; any other failure of a folder's flush is
/// logged as a warning and the write still succeeds). On macOS the flushes are full ones (F_FULLFSYNC,
/// or fsync where the filesystem lacks it). On Windows the file is flushed and both renames are
/// MoveFileEx with write-through, which returns once the move is on the disk; a new folder's entry is
/// left to the filesystem.
///
/// The previous file is kept in every failure but one: when the rename into `path` fails after `path` was
/// renamed to the backup, the backup is renamed back (best effort), so `path` keeps the previous file; only if
/// that fails too is there no file at `path`, the previous one only at BackupOf(path).
[[nodiscard]] std::expected<void, SaveFileError> WriteFileDurably(
    const std::filesystem::path& path,
    std::span<const std::byte> bytes,
    Backup backup = Backup::None
);

/// Writes `state` (at most MAX_SAVE_BYTES) compressed, under a header, to `path` through WriteFileDurably, which
/// documents the renames, the backup and what survives a power loss. When the previous save is left only at
/// BackupOf(path), Saves::Read recovers it.
[[nodiscard]] std::expected<void, SaveFileError> WriteSaveFile(
    const std::filesystem::path& path,
    std::span<const std::byte> state,
    Backup backup = Backup::Keep
);

/// Reads the state saved at `path`. A missing file is refused as NoSave, a file that is there but can't
/// be opened or read (locked, not permitted, a folder, an I/O error) as Unreadable, a save of another
/// SAVE_FILE_VERSION as OtherVersion, and everything else (a wrong header, sizes that don't add up,
/// bytes that don't decompress to exactly the size and checksum recorded) as Damaged.
[[nodiscard]] std::expected<std::vector<std::byte>, LoadRefusal> ReadSaveFile(const std::filesystem::path& path);

} // namespace core
