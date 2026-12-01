#include "core/archive.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/save_file.hpp"

#include <doctest/doctest.h>

namespace {

// A folder of its own under the system's temporary folder, removed when the test ends.
class Scratch {
public:
    explicit Scratch(std::string_view name)
      : m_folder{ std::filesystem::temp_directory_path() / std::format("project_n_save_file_tests_{}", name) } {
        std::filesystem::remove_all(m_folder);
    }
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;
    Scratch(Scratch&&) = delete;
    Scratch& operator=(Scratch&&) = delete;
    ~Scratch() {
        std::error_code ignored;
        std::filesystem::remove_all(m_folder, ignored);
    }

    [[nodiscard]] const std::filesystem::path& Folder() const {
        return m_folder;
    }

private:
    std::filesystem::path m_folder;
};

std::vector<std::byte> Pattern(std::size_t size) {
    constexpr std::size_t PERIOD = 251;
    std::vector<std::byte> bytes(size);
    for (std::size_t i = 0; i < size; ++i) {
        bytes[i] = static_cast<std::byte>((i * i) % PERIOD);
    }
    return bytes;
}

const char* Chars(std::span<const std::byte> bytes) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): char APIs read bytes; chars may alias any object
    return reinterpret_cast<const char*>(bytes.data());
}

char* WritableChars(std::span<std::byte> bytes) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): char APIs write bytes; chars may alias any object
    return reinterpret_cast<char*>(bytes.data());
}

void WriteRaw(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    std::ofstream output{ path, std::ios::binary | std::ios::trunc };
    output.write(Chars(bytes), static_cast<std::streamsize>(bytes.size()));
}

std::vector<std::byte> ReadRaw(const std::filesystem::path& path) {
    std::vector<std::byte> bytes(static_cast<std::size_t>(std::filesystem::file_size(path)));
    std::ifstream input{ path, std::ios::binary };
    input.read(WritableChars(bytes), static_cast<std::streamsize>(bytes.size()));
    return bytes;
}

TEST_CASE("a state saved is read back byte for byte, with no temporary file left") {
    constexpr std::size_t SIZE = 100'000;
    const Scratch scratch{ "round_trip" };
    const std::filesystem::path path = scratch.Folder() / "saves" / "slot.pns";
    const std::vector<std::byte> state = Pattern(SIZE);

    const auto written = core::WriteSaveFile(path, state);
    REQUIRE(written.has_value());
    CHECK(std::filesystem::file_size(path) < SIZE); // compressed
    CHECK(std::ranges::distance(std::filesystem::directory_iterator{ path.parent_path() }) == 1);
    const auto read = core::ReadSaveFile(path);
    REQUIRE(read.has_value());
    CHECK(*read == state);
}

TEST_CASE("an empty state round-trips") {
    const Scratch scratch{ "empty" };
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    const auto written = core::WriteSaveFile(path, {});
    REQUIRE(written.has_value());
    const auto read = core::ReadSaveFile(path);
    REQUIRE(read.has_value());
    CHECK(read->empty());
}

TEST_CASE("a new save replaces the old one") {
    constexpr std::size_t OLD = 1'000;
    constexpr std::size_t NEW = 2'000;
    const Scratch scratch{ "replace" };
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    const auto writtenOld = core::WriteSaveFile(path, Pattern(OLD));
    REQUIRE(writtenOld.has_value());
    const auto writtenNew = core::WriteSaveFile(path, Pattern(NEW));
    REQUIRE(writtenNew.has_value());
    const auto read = core::ReadSaveFile(path);
    REQUIRE(read.has_value());
    CHECK(read->size() == NEW);
}

TEST_CASE("a missing file fails to read") {
    const Scratch scratch{ "missing" };
    const auto missing = core::ReadSaveFile(scratch.Folder() / "none.pns");
    CHECK_FALSE(missing.has_value());
}

TEST_CASE("a file that isn't a save fails to read") {
    constexpr std::size_t SIZE = 64;
    const Scratch scratch{ "not_a_save" };
    std::filesystem::create_directories(scratch.Folder());
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    WriteRaw(path, Pattern(SIZE));
    const auto notASave = core::ReadSaveFile(path);
    CHECK_FALSE(notASave.has_value());
}

TEST_CASE("a truncated or corrupted save fails to read") {
    constexpr std::size_t SIZE = 10'000;
    constexpr std::size_t CUT = 10;
    const Scratch scratch{ "broken" };
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    const auto written = core::WriteSaveFile(path, Pattern(SIZE));
    REQUIRE(written.has_value());
    const std::vector<std::byte> good = ReadRaw(path);

    WriteRaw(path, std::span{ good }.first(good.size() - CUT));
    const auto truncated = core::ReadSaveFile(path);
    CHECK_FALSE(truncated.has_value());

    constexpr std::byte FLIP{ 0xff };
    std::vector<std::byte> corrupted = good;
    corrupted.back() ^= FLIP;
    corrupted[corrupted.size() / 2] ^= FLIP;
    WriteRaw(path, corrupted);
    const auto readCorrupted = core::ReadSaveFile(path);
    CHECK_FALSE(readCorrupted.has_value());
}

TEST_CASE("a tiny save whose header claims a huge state is refused as sizes that don't add up") {
    constexpr u64 MAGIC = 0x0045'5641'535f'4e50ULL; // "PN_SAVE\0", as save_file.cpp writes it
    constexpr u64 CLAIMED_STATE_BYTES = core::MAX_SAVE_BYTES;
    constexpr std::array<std::byte, 4> PAYLOAD{};
    constexpr u64 CHECKSUM = 0;
    const Scratch scratch{ "huge_claim" };
    std::filesystem::create_directories(scratch.Folder());
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    std::vector<std::byte> file;
    core::Writer header{ file };
    header(MAGIC, core::SAVE_FILE_VERSION, CLAIMED_STATE_BYTES, u64{ PAYLOAD.size() }, CHECKSUM);
    file.insert(file.end(), PAYLOAD.begin(), PAYLOAD.end());
    WriteRaw(path, file);

    const auto read = core::ReadSaveFile(path);
    REQUIRE_FALSE(read.has_value());
    const std::string& message = read.error().message;
    const std::string why = message.substr(message.rfind(": ") + 2); // after "a broken save file: <path>: "
    CHECK(why == "its sizes don't add up");
}

TEST_CASE("a header whose state size the body doesn't hold is refused as undecompressable, however the ratio looks") {
    constexpr u64 MAGIC = 0x0045'5641'535f'4e50ULL; // "PN_SAVE\0", as save_file.cpp writes it
    constexpr u64 CLAIMED_STATE_BYTES = 100'000;    // within the ratio a 4-byte body could stand for
    constexpr std::array<std::byte, 4> NOT_A_FRAME{};
    constexpr u64 CHECKSUM = 0;
    constexpr std::size_t SIZE = 10'000;
    constexpr std::size_t STATE_BYTES_AT = sizeof(u64) + sizeof(u32); // after the magic and the version
    const Scratch scratch{ "claim_not_held" };
    std::filesystem::create_directories(scratch.Folder());
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    const auto why = [&path] {
        const auto read = core::ReadSaveFile(path);
        REQUIRE_FALSE(read.has_value());
        const std::string& message = read.error().message;
        return message.substr(message.rfind(": ") + 2);
    };

    std::vector<std::byte> file;
    core::Writer header{ file };
    header(MAGIC, core::SAVE_FILE_VERSION, CLAIMED_STATE_BYTES, u64{ NOT_A_FRAME.size() }, CHECKSUM);
    file.insert(file.end(), NOT_A_FRAME.begin(), NOT_A_FRAME.end());
    WriteRaw(path, file);
    CHECK(why() == "its contents don't decompress");

    // A real frame under a header that claims more state than the frame holds.
    REQUIRE(core::WriteSaveFile(path, Pattern(SIZE)).has_value());
    std::vector<std::byte> real = ReadRaw(path);
    std::vector<std::byte> claim;
    core::Writer{ claim }(u64{ SIZE * 2 });
    std::ranges::copy(claim, real.begin() + STATE_BYTES_AT);
    WriteRaw(path, real);
    CHECK(why() == "its contents don't decompress");
}

// The container's version went up when Zstandard replaced LZ4: a file of the old framing, or of any other version, is
// refused by name, not decompressed as the wrong format.
TEST_CASE("a save of another file version, the LZ4 one included, is refused as its version") {
    constexpr u64 MAGIC = 0x0045'5641'535f'4e50ULL; // "PN_SAVE\0", as save_file.cpp writes it
    constexpr u32 LZ4_VERSION = 1;
    constexpr u32 NEXT_VERSION = core::SAVE_FILE_VERSION + 1;
    constexpr u64 STATE_BYTES = 16;
    constexpr std::array<std::byte, 8> PAYLOAD{};
    constexpr u64 CHECKSUM = 0;
    const Scratch scratch{ "other_version" };
    std::filesystem::create_directories(scratch.Folder());
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    for (const u32 version : { LZ4_VERSION, NEXT_VERSION }) {
        std::vector<std::byte> file;
        core::Writer header{ file };
        header(MAGIC, version, STATE_BYTES, u64{ PAYLOAD.size() }, CHECKSUM);
        file.insert(file.end(), PAYLOAD.begin(), PAYLOAD.end());
        WriteRaw(path, file);

        const auto read = core::ReadSaveFile(path);
        REQUIRE_FALSE(read.has_value());
        CHECK(read.error().message.contains(std::format("its format is version {}, not {}", version, core::SAVE_FILE_VERSION)));
    }
}

TEST_CASE("a save whose final rename fails leaves no temporary file beside it") {
    constexpr std::size_t SIZE = 1'000;
    const Scratch scratch{ "rename_fails" };
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    // A non-empty folder where the save goes: no file can be renamed over it.
    std::filesystem::create_directories(path);
    WriteRaw(path / "keep", Pattern(SIZE));

    const auto written = core::WriteSaveFile(path, Pattern(SIZE));
    REQUIRE_FALSE(written.has_value());
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    const bool temporaryLeft = std::filesystem::exists(temporary);
    CHECK_FALSE(temporaryLeft);
}

TEST_CASE("a slot that is a folder is refused as unreadable, not damaged") {
    const Scratch scratch{ "unreadable" };
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    std::filesystem::create_directories(path);

    const auto read = core::ReadSaveFile(path);
    REQUIRE_FALSE(read.has_value());
    CHECK(read.error().kind == core::LoadFailure::Unreadable);
}

TEST_CASE("a save whose checksum doesn't match its contents is refused as its checksum") {
    constexpr std::size_t SIZE = 5'000;
    constexpr std::size_t CHECKSUM_AT = sizeof(u64) + sizeof(u32) + (2 * sizeof(u64)); // after the magic, version and sizes
    const Scratch scratch{ "checksum" };
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    REQUIRE(core::WriteSaveFile(path, Pattern(SIZE)).has_value());
    std::vector<std::byte> file = ReadRaw(path);
    file[CHECKSUM_AT] ^= std::byte{ 1 };
    WriteRaw(path, file);

    const auto read = core::ReadSaveFile(path);
    REQUIRE_FALSE(read.has_value());
    CHECK(read.error().kind == core::LoadFailure::Damaged);
    CHECK(read.error().message.contains("checksum"));
}

TEST_CASE("a second save keeps the first as the backup") {
    constexpr std::size_t FIRST = 1'000;
    constexpr std::size_t SECOND = 2'000;
    const Scratch scratch{ "backup" };
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    REQUIRE(core::WriteSaveFile(path, Pattern(FIRST)).has_value());
    REQUIRE(core::WriteSaveFile(path, Pattern(SECOND)).has_value());

    const auto backup = core::ReadSaveFile(core::BackupOf(path));
    REQUIRE(backup.has_value());
    CHECK(*backup == Pattern(FIRST));
    const auto slot = core::ReadSaveFile(path);
    REQUIRE(slot.has_value());
    CHECK(*slot == Pattern(SECOND));
    CHECK(core::BackupOf(path).filename() == "slot.pns.bak");
}

TEST_CASE("a missing save is refused as no save, another file version as another version") {
    constexpr u64 MAGIC = 0x0045'5641'535f'4e50ULL; // "PN_SAVE\0", as save_file.cpp writes it
    constexpr u32 NEXT_VERSION = core::SAVE_FILE_VERSION + 1;
    constexpr std::array<std::byte, 8> PAYLOAD{};
    const Scratch scratch{ "kinds" };
    std::filesystem::create_directories(scratch.Folder());
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    const auto missing = core::ReadSaveFile(path);
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().kind == core::LoadFailure::NoSave);

    std::vector<std::byte> file;
    core::Writer header{ file };
    header(MAGIC, NEXT_VERSION, u64{ 16 }, u64{ PAYLOAD.size() }, u64{ 0 });
    file.insert(file.end(), PAYLOAD.begin(), PAYLOAD.end());
    WriteRaw(path, file);
    const auto other = core::ReadSaveFile(path);
    REQUIRE_FALSE(other.has_value());
    CHECK(other.error().kind == core::LoadFailure::OtherVersion);

    WriteRaw(path, Pattern(3));
    const auto damaged = core::ReadSaveFile(path);
    REQUIRE_FALSE(damaged.has_value());
    CHECK(damaged.error().kind == core::LoadFailure::Damaged);
}

TEST_CASE("write failures are told apart by kind") {
    CHECK(core::SaveFailureOf(std::make_error_code(std::errc::no_space_on_device)) == core::SaveFailure::DiskFull);
    CHECK(core::SaveFailureOf(std::make_error_code(std::errc::permission_denied)) == core::SaveFailure::NotAllowed);
    CHECK(core::SaveFailureOf(std::make_error_code(std::errc::read_only_file_system)) == core::SaveFailure::NotAllowed);
    CHECK(core::SaveFailureOf(std::make_error_code(std::errc::operation_not_permitted)) == core::SaveFailure::NotAllowed);
    CHECK(core::SaveFailureOf(std::make_error_code(std::errc::io_error)) == core::SaveFailure::Other);
}

TEST_CASE("a third save replaces the backup with the second") {
    constexpr std::size_t FIRST = 1'000;
    constexpr std::size_t SECOND = 2'000;
    constexpr std::size_t THIRD = 3'000;
    const Scratch scratch{ "third" };
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    REQUIRE(core::WriteSaveFile(path, Pattern(FIRST)).has_value());
    REQUIRE(core::WriteSaveFile(path, Pattern(SECOND)).has_value());
    REQUIRE(core::WriteSaveFile(path, Pattern(THIRD)).has_value());

    const auto backup = core::ReadSaveFile(core::BackupOf(path));
    REQUIRE(backup.has_value());
    CHECK(*backup == Pattern(SECOND));
    const auto slot = core::ReadSaveFile(path);
    REQUIRE(slot.has_value());
    CHECK(*slot == Pattern(THIRD));
}

TEST_CASE("a save written without a backup leaves no backup") {
    constexpr std::size_t FIRST = 1'000;
    constexpr std::size_t SECOND = 2'000;
    const Scratch scratch{ "no_backup" };
    const std::filesystem::path path = scratch.Folder() / "slot.pns";
    REQUIRE(core::WriteSaveFile(path, Pattern(FIRST), core::Backup::None).has_value());
    REQUIRE(core::WriteSaveFile(path, Pattern(SECOND), core::Backup::None).has_value());

    const bool backupExists = std::filesystem::exists(core::BackupOf(path));
    CHECK_FALSE(backupExists);
    const auto slot = core::ReadSaveFile(path);
    REQUIRE(slot.has_value());
    CHECK(*slot == Pattern(SECOND));
}

TEST_CASE("a durable write replaces the file and leaves no temporary") {
    const Scratch scratch{ "durable" };
    const std::filesystem::path path = scratch.Folder() / "plain.txt";
    constexpr std::string_view OLD = "old";
    constexpr std::string_view NEW = "new";
    REQUIRE(core::WriteFileDurably(path, std::as_bytes(std::span{ OLD })).has_value());
    REQUIRE(core::WriteFileDurably(path, std::as_bytes(std::span{ NEW })).has_value());

    std::ifstream input{ path, std::ios::binary };
    const std::string text{ std::istreambuf_iterator<char>{ input }, std::istreambuf_iterator<char>{} };
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    CHECK(text == NEW);
    CHECK_FALSE(std::filesystem::exists(temporary));
    CHECK_FALSE(std::filesystem::exists(core::BackupOf(path)));
}

#ifndef _WIN32
TEST_CASE("a durable write through a symlink keeps the link and replaces what it points at") {
    const Scratch scratch{ "symlink" };
    const std::filesystem::path real = scratch.Folder() / "real" / "settings.yaml";
    const std::filesystem::path link = scratch.Folder() / "settings.yaml";
    constexpr std::string_view OLD = "old";
    constexpr std::string_view NEW = "new";
    REQUIRE(core::WriteFileDurably(real, std::as_bytes(std::span{ OLD })).has_value());
    std::filesystem::create_symlink(std::filesystem::path{ "real" } / "settings.yaml", link); // relative to the link's folder
    REQUIRE(core::WriteFileDurably(link, std::as_bytes(std::span{ NEW }), core::Backup::Keep).has_value());

    std::ifstream input{ real, std::ios::binary };
    const std::string text{ std::istreambuf_iterator<char>{ input }, std::istreambuf_iterator<char>{} };
    CHECK(std::filesystem::is_symlink(link));
    CHECK(text == NEW);
    CHECK(std::filesystem::exists(core::BackupOf(real)));
    CHECK_FALSE(std::filesystem::exists(core::BackupOf(link)));
}

TEST_CASE("a durable write through a dangling symlink creates its target") {
    const Scratch scratch{ "dangling" };
    const std::filesystem::path link = scratch.Folder() / "settings.yaml";
    constexpr std::string_view NEW = "new";
    std::filesystem::create_directories(scratch.Folder());
    std::filesystem::create_symlink("elsewhere.yaml", link);
    REQUIRE(core::WriteFileDurably(link, std::as_bytes(std::span{ NEW })).has_value());

    CHECK(std::filesystem::is_symlink(link));
    CHECK(std::filesystem::is_regular_file(scratch.Folder() / "elsewhere.yaml"));
}
#endif

} // namespace
