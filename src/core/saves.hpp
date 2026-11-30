#pragma once

/// @file
/// @ingroup core
/// The save system: one save slot on disk, written by a background job so
/// the logic thread never waits on the disk, and read back validated. What goes into a save is
/// the caller's business (core::Logic); this only stores and fetches its bytes.

#include "core/jobs.hpp"
#include "core/save_file.hpp"
#include "core/save_outcome.hpp"

#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace core {

/// What Saves::Read found: the state's bytes, and whether they came from the backup because the slot itself
/// couldn't be read.
struct SavedState {
    std::vector<std::byte> bytes; ///< The state's bytes.
    bool fromBackup = false;      ///< Whether the slot was lost or damaged and its backup was read.
};

/// One save slot, written and read through a job system's background job.
class Saves {
public:
    /// Saves to and loads from `slot`, writing on `jobs`, which must outlive it; with an empty
    /// path, writes and reads are refused with a warning (no folder for saves was found). With
    /// Backup::None a write keeps no backup and a read never falls back to one.
    Saves(std::filesystem::path slot, Jobs& jobs, Backup backup = Backup::Keep)
      : m_slot{ std::move(slot) }
      , m_jobs{ &jobs }
      , m_backup{ backup }
      , m_outcome{ std::make_shared<Outcome>() } {
    }
    Saves(const Saves&) = delete;
    Saves& operator=(const Saves&) = delete;
    Saves(Saves&&) = delete;
    Saves& operator=(Saves&&) = delete;
    ~Saves() = default;

    /// Writes `state` to the slot on the background job and returns at once; the outcome is
    /// logged and kept for TakeWritten(). A write still in progress finishes first. With no slot,
    /// the outcome is SaveFailure::NoFolder at once. On the thread that created the job system.
    void Write(std::vector<std::byte> state);

    /// The outcome of the last write that finished, once; nothing when none has finished since
    /// the last call. Never blocks.
    [[nodiscard]] std::optional<std::expected<void, SaveFailure>> TakeWritten();

    /// Waits for a write in progress, then reads the slot (core::ReadSaveFile); a slot that is
    /// missing or damaged is read from its backup (core::BackupOf), logged as a warning; a slot
    /// kept with Backup::None has none. A slot that is there but can't be read (LoadFailure::Unreadable) or is
    /// of another version is refused without reading the backup. Writes after a read from the backup
    /// replace the slot without rotating it over that backup until one succeeds or a read finds the slot good.
    /// With no slot: LoadFailure::NoFolder. On the thread that created the job system.
    [[nodiscard]] std::expected<SavedState, LoadRefusal> Read();

    /// The slot's path; empty when there is none.
    [[nodiscard]] const std::filesystem::path& Slot() const {
        return m_slot;
    }

private:
    std::filesystem::path m_slot;
    Jobs* m_jobs;
    Backup m_backup;

    /// The last finished write's outcome, shared with the job that sets it, which may outlive a call.
    struct Outcome {
        std::mutex mutex;
        std::optional<std::expected<void, SaveFailure>> written;
        /// Whether the last Read() took the backup because the slot was missing or damaged, and no write has since
        /// replaced the slot. Kept here because the write's job clears it when it succeeds.
        bool slotLost = false;
    };
    std::shared_ptr<Outcome> m_outcome;
};

} // namespace core
