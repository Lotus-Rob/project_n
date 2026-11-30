#include "core/saves.hpp"

#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/log.hpp"
#include "core/path_text.hpp"
#include "core/profile.hpp"
#include "core/save_file.hpp"

namespace core {

void Saves::Write(std::vector<std::byte> state) {
    PN_PROFILE_ZONE();
    if (m_slot.empty()) {
        PN_LOG_WARNING("not saved: there is no folder for saves");
        const std::scoped_lock lock{ m_outcome->mutex };
        m_outcome->written = std::unexpected{ SaveFailure::NoFolder };
        return;
    }
    m_jobs->Background([slot = m_slot, bytes = std::move(state), outcome = m_outcome, kept = m_backup] {
        // Decided here, once the writes before this one have finished: a slot the last read found missing or damaged
        // isn't rotated over the backup that stood in for it, until a write replaces it.
        bool slotLost = false;
        {
            const std::scoped_lock lock{ outcome->mutex };
            slotLost = outcome->slotLost;
        }
        const Backup backup = slotLost ? Backup::None : kept;
        const auto keep = [&outcome, slotLost](std::expected<void, SaveFailure> result) {
            const std::scoped_lock lock{ outcome->mutex };
            outcome->written = result;
            if (slotLost && result) {
                outcome->slotLost = false;
            }
        };
        try {
            const std::expected<void, SaveFileError> written = WriteSaveFile(slot, bytes, backup);
            if (written) {
                PN_LOG_INFO("saved the game to {}", PathText(slot));
            }
            else {
                PN_LOG_ERROR("{}", written.error().message);
            }
            keep(written ? std::expected<void, SaveFailure>{} : std::unexpected{ written.error().kind });
        }
        catch (...) {
            keep(std::unexpected{ SaveFailure::Other });
            throw; // the job system logs it
        }
    });
}

std::optional<std::expected<void, SaveFailure>> Saves::TakeWritten() {
    const std::scoped_lock lock{ m_outcome->mutex };
    return std::exchange(m_outcome->written, std::nullopt);
}

std::expected<SavedState, LoadRefusal> Saves::Read() {
    PN_PROFILE_ZONE();
    if (m_slot.empty()) {
        return std::unexpected{ LoadRefusal{ .kind = LoadFailure::NoFolder, .message = "there is no folder for saves" } };
    }
    // A save still being written is the newest.
    if (const std::expected<void, Error> waited = m_jobs->WaitForBackground(); !waited) {
        PN_LOG_WARNING("the last save failed, so the one before it is read");
    }
    std::expected<std::vector<std::byte>, LoadRefusal> slot = ReadSaveFile(m_slot);
    const auto setSlotLost = [this](bool lost) {
        const std::scoped_lock lock{ m_outcome->mutex };
        m_outcome->slotLost = lost;
    };
    if (slot) {
        setSlotLost(false);
        return SavedState{ .bytes = std::move(*slot) };
    }
    if (slot.error().kind != LoadFailure::Damaged && slot.error().kind != LoadFailure::NoSave) {
        return std::unexpected{ std::move(slot.error()) };
    }
    if (m_backup == Backup::None) {
        return std::unexpected{ std::move(slot.error()) };
    }
    std::expected<std::vector<std::byte>, LoadRefusal> backup = ReadSaveFile(BackupOf(m_slot));
    if (!backup) {
        slot.error().message += std::format("; its backup: {}", backup.error().message);
        return std::unexpected{ std::move(slot.error()) };
    }
    setSlotLost(true);
    PN_LOG_WARNING(
        "the save at {} is {}; reading its backup",
        PathText(m_slot),
        slot.error().kind == LoadFailure::NoSave ? "missing" : "damaged"
    );
    return SavedState{ .bytes = std::move(*backup), .fromBackup = true };
}

} // namespace core
