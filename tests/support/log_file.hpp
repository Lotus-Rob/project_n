#pragma once

/// @file
/// The test process's log file, for tests that check what was logged: core::log::Start() runs once per process, so every
/// test of a suite shares it, and a test reads only what it logged after a mark it took.

#include "core/log.hpp"
#include "core/types.hpp"

#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace test {

/// How many runs' logs StartedLogFolder() seeds its folder with before Start(): one more than Start() keeps.
inline constexpr i32 EARLIER_LOG_RUNS = 10;

/// The folder the process logs to, logging started on the first call in `owner`'s own folder in the working directory
/// (the build's), not the shared temp folder another run could own, nor one a test file's run in another process uses at
/// the same time. The folder is seeded first with logs from EARLIER_LOG_RUNS runs (`project_n.log` holding "run 0", the
/// newest, `project_n.<n>.log` "run <n>"), and its name holds characters outside every ANSI code page, so every test that
/// logs also runs the way a player's folder does. A later call naming another owner gets the folder the first started.
[[nodiscard]] inline std::filesystem::path StartedLogFolder(std::string_view owner) {
    [[maybe_unused]] static const bool started = [owner] {
        const std::filesystem::path folder = std::filesystem::current_path() / std::format("logs_{}", owner) / u8"项目_é_🎮";
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        std::ofstream{ folder / "project_n.log" } << "run 0";
        for (i32 run = 1; run < EARLIER_LOG_RUNS; ++run) {
            std::ofstream{ folder / std::format("project_n.{}.log", run) } << std::format("run {}", run);
        }
        core::log::Start(folder);
        return true;
    }();
    return core::log::Folder();
}

/// The whole of `file`, as text.
[[nodiscard]] inline std::string ReadText(const std::filesystem::path& file) {
    std::ifstream stream{ file, std::ios::binary };
    return { std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
}

/// The current log file's text once every message logged so far is written, logging started for `owner`
/// (StartedLogFolder()) if it wasn't.
[[nodiscard]] inline std::string LogText(std::string_view owner) {
    const std::filesystem::path folder = StartedLogFolder(owner);
    core::log::Root()->flush_log();
    return ReadText(folder / "project_n.log");
}

/// How many lines of `text` (log lines) carry the level `level` ("WARNING", "ERROR"), as the log's pattern writes it.
[[nodiscard]] inline std::size_t LinesAt(std::string_view text, std::string_view level) {
    const std::string tag = std::format("LOG_{} ", level);
    std::size_t count = 0;
    for (std::size_t at = text.find(tag); at != std::string_view::npos; at = text.find(tag, at + tag.size())) {
        ++count;
    }
    return count;
}

} // namespace test
