#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/jobs.hpp"
#include "core/save_file.hpp"
#include "core/saves.hpp"

#include <doctest/doctest.h>

namespace {

// A slot in a folder of its own, removed when the test ends.
class Folder {
public:
    explicit Folder(const std::filesystem::path& name)
      : m_path{ std::filesystem::temp_directory_path() / (std::filesystem::path{ "project_n_saves_tests_" } += name) } {
        std::filesystem::remove_all(m_path);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    Folder(Folder&&) = delete;
    Folder& operator=(Folder&&) = delete;
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(m_path, ignored);
    }

    [[nodiscard]] std::filesystem::path Slot() const {
        return m_path / "slot.pns";
    }

private:
    std::filesystem::path m_path;
};

std::vector<std::byte> State(std::size_t size, u8 fill) {
    return std::vector<std::byte>(size, std::byte{ fill });
}

TEST_CASE("a state written is read back, the read waiting for the write") {
    constexpr std::size_t SIZE = 50'000;
    constexpr u8 FILL = 7;
    const Folder folder{ "round_trip" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    saves.Write(State(SIZE, FILL));
    const auto read = saves.Read();
    REQUIRE(read.has_value());
    CHECK(read->bytes == State(SIZE, FILL));
}

TEST_CASE("the last state written is the one read") {
    constexpr std::size_t SIZE = 1'000;
    constexpr u8 FIRST = 1;
    constexpr u8 SECOND = 2;
    const Folder folder{ "last" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    saves.Write(State(SIZE, FIRST));
    saves.Write(State(SIZE, SECOND));
    const auto read = saves.Read();
    REQUIRE(read.has_value());
    CHECK(read->bytes == State(SIZE, SECOND));
}

TEST_CASE("with no slot, writes are refused and reads fail") {
    constexpr std::size_t SIZE = 10;
    core::Jobs jobs{ 1 };
    core::Saves saves({}, jobs);
    saves.Write(State(SIZE, 0));
    const auto read = saves.Read();
    REQUIRE_FALSE(read.has_value());
    CHECK(read.error().kind == core::LoadFailure::NoFolder);
}

TEST_CASE("reading an empty slot fails") {
    const Folder folder{ "empty" };
    core::Jobs jobs{ 1 };
    core::Saves saves(folder.Slot(), jobs);
    const auto read = saves.Read();
    CHECK_FALSE(read.has_value());
}

TEST_CASE("a state is written and read back in a folder named outside the ANSI code page") {
    constexpr std::size_t SIZE = 1'000;
    constexpr u8 FILL = 3;
    const Folder folder{ u8"项目_é_🎮" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    saves.Write(State(SIZE, FILL));
    const auto read = saves.Read();
    REQUIRE(read.has_value());
    CHECK(read->bytes == State(SIZE, FILL));
    CHECK(std::filesystem::exists(folder.Slot()));
}

[[noreturn]] void FailTheDisk() {
    throw std::runtime_error{ "disk" };
}

TEST_CASE("a read after a save that failed in the background still reads the save before it") {
    constexpr std::size_t SIZE = 1'000;
    constexpr u8 FILL = 5;
    const Folder folder{ "failed" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    saves.Write(State(SIZE, FILL));
    REQUIRE(jobs.WaitForBackground());
    jobs.Background(&FailTheDisk);
    const auto read = saves.Read();
    REQUIRE(read.has_value());
    CHECK(read->bytes == State(SIZE, FILL));
}

TEST_CASE("a damaged save is read from its backup") {
    constexpr std::size_t SIZE = 1'000;
    constexpr u8 FIRST = 1;
    constexpr u8 SECOND = 2;
    constexpr std::uintmax_t CUT = 10;
    const Folder folder{ "damaged" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    saves.Write(State(SIZE, FIRST));
    saves.Write(State(SIZE, SECOND));
    REQUIRE(jobs.WaitForBackground());
    std::filesystem::resize_file(folder.Slot(), CUT);
    const auto read = saves.Read();
    REQUIRE(read.has_value());
    CHECK(read->bytes == State(SIZE, FIRST));
    CHECK(read->fromBackup);
}

TEST_CASE("a save lost between its renames is read from its backup") {
    constexpr std::size_t SIZE = 1'000;
    constexpr u8 FIRST = 1;
    constexpr u8 SECOND = 2;
    const Folder folder{ "lost" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    saves.Write(State(SIZE, FIRST));
    saves.Write(State(SIZE, SECOND));
    REQUIRE(jobs.WaitForBackground());
    std::filesystem::remove(folder.Slot());
    const auto read = saves.Read();
    REQUIRE(read.has_value());
    CHECK(read->bytes == State(SIZE, FIRST));
    CHECK(read->fromBackup);
}

TEST_CASE("a damaged save with no backup is refused as damaged") {
    constexpr std::size_t SIZE = 1'000;
    constexpr std::uintmax_t CUT = 10;
    const Folder folder{ "damaged_alone" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    saves.Write(State(SIZE, 1));
    REQUIRE(jobs.WaitForBackground());
    std::filesystem::resize_file(folder.Slot(), CUT);
    const auto read = saves.Read();
    REQUIRE_FALSE(read.has_value());
    CHECK(read.error().kind == core::LoadFailure::Damaged);
}

TEST_CASE("a write's outcome is taken once, after it finishes") {
    constexpr std::size_t SIZE = 1'000;
    const Folder folder{ "outcome" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    CHECK_FALSE(saves.TakeWritten().has_value());
    saves.Write(State(SIZE, 1));
    REQUIRE(saves.Read().has_value()); // waits for the write
    const auto taken = saves.TakeWritten();
    if (!taken.has_value()) {
        FAIL("no outcome was kept");
        return;
    }
    const std::expected<void, core::SaveFailure> outcome = *taken;
    CHECK(outcome.has_value());
    CHECK_FALSE(saves.TakeWritten().has_value());
}

TEST_CASE("with no slot, a write's outcome is no folder") {
    constexpr std::size_t SIZE = 10;
    core::Jobs jobs{ 1 };
    core::Saves saves({}, jobs);
    saves.Write(State(SIZE, 0));
    const auto taken = saves.TakeWritten();
    if (!taken.has_value()) {
        FAIL("no outcome was kept");
        return;
    }
    const std::expected<void, core::SaveFailure> outcome = *taken;
    REQUIRE_FALSE(outcome.has_value());
    CHECK(outcome.error() == core::SaveFailure::NoFolder);
}

TEST_CASE("a third save leaves the second as the backup a damaged slot is read from") {
    constexpr std::size_t SIZE = 1'000;
    constexpr u8 FIRST = 1;
    constexpr u8 SECOND = 2;
    constexpr u8 THIRD = 3;
    constexpr std::uintmax_t CUT = 10;
    const Folder folder{ "third" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    saves.Write(State(SIZE, FIRST));
    saves.Write(State(SIZE, SECOND));
    saves.Write(State(SIZE, THIRD));
    REQUIRE(jobs.WaitForBackground());
    std::filesystem::resize_file(folder.Slot(), CUT);
    const auto read = saves.Read();
    REQUIRE(read.has_value());
    CHECK(read->bytes == State(SIZE, SECOND));
}

TEST_CASE("two writes back to back leave the second's outcome, taken once") {
    constexpr std::size_t SIZE = 1'000;
    const Folder folder{ "two_outcomes" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    saves.Write(State(SIZE, 1));
    saves.Write(State(SIZE, 2));
    REQUIRE(jobs.WaitForBackground());
    const auto taken = saves.TakeWritten();
    if (!taken.has_value()) {
        FAIL("no outcome was kept");
        return;
    }
    const std::expected<void, core::SaveFailure> outcome = *taken;
    CHECK(outcome.has_value());
    CHECK_FALSE(saves.TakeWritten().has_value());
    const auto read = saves.Read();
    REQUIRE(read.has_value());
    CHECK(read->bytes == State(SIZE, 2));
}

TEST_CASE("a slot kept without a backup writes no backup and is never read from one") {
    constexpr std::size_t SIZE = 1'000;
    constexpr std::uintmax_t CUT = 10;
    const Folder folder{ "no_backup" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs, core::Backup::None);
    saves.Write(State(SIZE, 1));
    saves.Write(State(SIZE, 2));
    REQUIRE(jobs.WaitForBackground());
    const bool backupExists = std::filesystem::exists(core::BackupOf(folder.Slot()));
    CHECK_FALSE(backupExists);

    // A backup left by an older game must not stand in for the damaged slot.
    std::filesystem::copy_file(folder.Slot(), core::BackupOf(folder.Slot()));
    std::filesystem::resize_file(folder.Slot(), CUT);
    const auto read = saves.Read();
    REQUIRE_FALSE(read.has_value());
    CHECK(read.error().kind == core::LoadFailure::Damaged);
}

TEST_CASE("a save written after a read fell back to the backup leaves that backup alone") {
    constexpr std::size_t SIZE = 1'000;
    constexpr u8 FIRST = 1;
    constexpr u8 SECOND = 2;
    constexpr u8 THIRD = 3;
    constexpr u8 FOURTH = 4;
    constexpr std::uintmax_t CUT = 10;
    const Folder folder{ "keep_good_backup" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    saves.Write(State(SIZE, FIRST));
    saves.Write(State(SIZE, SECOND));
    saves.Write(State(SIZE, THIRD));
    REQUIRE(jobs.WaitForBackground());
    std::filesystem::resize_file(folder.Slot(), CUT);
    const auto read = saves.Read();
    REQUIRE(read.has_value());
    REQUIRE(read->fromBackup);

    saves.Write(State(SIZE, FOURTH));
    REQUIRE(jobs.WaitForBackground());
    const auto backup = core::ReadSaveFile(core::BackupOf(folder.Slot()));
    REQUIRE(backup.has_value());
    CHECK(*backup == State(SIZE, SECOND));
    const auto slot = core::ReadSaveFile(folder.Slot());
    REQUIRE(slot.has_value());
    CHECK(*slot == State(SIZE, FOURTH));
}

TEST_CASE("a slot that can't be read is refused as unreadable, its backup untouched") {
    constexpr std::size_t SIZE = 1'000;
    const Folder folder{ "unreadable" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    saves.Write(State(SIZE, 1));
    REQUIRE(jobs.WaitForBackground());
    std::filesystem::rename(folder.Slot(), core::BackupOf(folder.Slot()));
    std::filesystem::create_directories(folder.Slot());
    const auto read = saves.Read();
    REQUIRE_FALSE(read.has_value());
    CHECK(read.error().kind == core::LoadFailure::Unreadable);
}

TEST_CASE("a slot of another file version is refused as its version, though its backup is good") {
    constexpr std::size_t SIZE = 1'000;
    constexpr std::streamoff VERSION_AT = sizeof(u64);
    constexpr u32 NEXT_VERSION = core::SAVE_FILE_VERSION + 1;
    const Folder folder{ "other_version" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    saves.Write(State(SIZE, 1));
    saves.Write(State(SIZE, 2));
    REQUIRE(jobs.WaitForBackground());
    {
        std::fstream file{ folder.Slot(), std::ios::in | std::ios::out | std::ios::binary };
        file.seekp(VERSION_AT);
        const auto bytes = std::bit_cast<std::array<char, sizeof(u32)>>(NEXT_VERSION);
        file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    const auto read = saves.Read();
    REQUIRE_FALSE(read.has_value());
    CHECK(read.error().kind == core::LoadFailure::OtherVersion);
}

TEST_CASE("a write rotates normally once a read has found the slot good again") {
    constexpr std::size_t SIZE = 1'000;
    constexpr std::uintmax_t CUT = 10;
    constexpr u8 REPAIRED = 9;
    const Folder folder{ "rotates_again" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    saves.Write(State(SIZE, 1));
    saves.Write(State(SIZE, 2));
    REQUIRE(jobs.WaitForBackground());
    std::filesystem::resize_file(folder.Slot(), CUT);
    const auto fallback = saves.Read();
    REQUIRE(fallback.has_value());
    REQUIRE(fallback->fromBackup);
    const std::vector<std::byte> repaired = State(SIZE, REPAIRED);
    REQUIRE(core::WriteSaveFile(folder.Slot(), repaired, core::Backup::None).has_value());
    const auto read = saves.Read();
    REQUIRE(read.has_value());
    REQUIRE_FALSE(read->fromBackup);

    saves.Write(State(SIZE, 3));
    REQUIRE(jobs.WaitForBackground());
    const auto backup = core::ReadSaveFile(core::BackupOf(folder.Slot()));
    REQUIRE(backup.has_value());
    CHECK(*backup == repaired);
}

TEST_CASE("two writes queued after a fallback read: the first skips the rotation, the second rotates it") {
    constexpr std::size_t SIZE = 1'000;
    constexpr std::uintmax_t CUT = 10;
    const Folder folder{ "queued_after_fallback" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    for (const u8 fill : std::to_array<u8>({ 1, 2, 3 })) {
        saves.Write(State(SIZE, fill));
    }
    REQUIRE(jobs.WaitForBackground());
    std::filesystem::resize_file(folder.Slot(), CUT);
    const auto fallback = saves.Read();
    REQUIRE(fallback.has_value());
    REQUIRE(fallback->fromBackup);

    saves.Write(State(SIZE, 4));
    saves.Write(State(SIZE, 5));
    REQUIRE(jobs.WaitForBackground());
    const auto backup = core::ReadSaveFile(core::BackupOf(folder.Slot()));
    REQUIRE(backup.has_value());
    CHECK(*backup == State(SIZE, 4));
    const auto slot = core::ReadSaveFile(folder.Slot());
    REQUIRE(slot.has_value());
    CHECK(*slot == State(SIZE, 5));
}

TEST_CASE("a write that fails after a fallback read leaves the next write still sparing the backup") {
    constexpr std::size_t SIZE = 1'000;
    constexpr std::uintmax_t CUT = 10;
    const Folder folder{ "failed_after_fallback" };
    core::Jobs jobs{ 2 };
    core::Saves saves(folder.Slot(), jobs);
    for (const u8 fill : std::to_array<u8>({ 1, 2, 3 })) {
        saves.Write(State(SIZE, fill));
    }
    REQUIRE(jobs.WaitForBackground());
    std::filesystem::resize_file(folder.Slot(), CUT);
    const auto fallback = saves.Read();
    REQUIRE(fallback.has_value());
    REQUIRE(fallback->fromBackup);

    // A folder where the temporary file goes: the temporary file can't be written, so this write fails.
    const std::filesystem::path temporary = std::filesystem::path{ folder.Slot() } += ".tmp";
    std::filesystem::create_directories(temporary);
    saves.Write(State(SIZE, 4));
    REQUIRE(jobs.WaitForBackground());
    const auto failed = saves.TakeWritten();
    if (!failed.has_value()) {
        FAIL("no outcome was kept");
        return;
    }
    const std::expected<void, core::SaveFailure> outcome = *failed;
    REQUIRE_FALSE(outcome.has_value());
    CHECK_FALSE(std::filesystem::exists(temporary));

    saves.Write(State(SIZE, 5));
    REQUIRE(jobs.WaitForBackground());
    const auto backup = core::ReadSaveFile(core::BackupOf(folder.Slot()));
    REQUIRE(backup.has_value());
    CHECK(*backup == State(SIZE, 2));
}

} // namespace
