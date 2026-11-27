#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/log.hpp"
#include "support/log_file.hpp"

#include <doctest/doctest.h>

namespace {

// Quill's loggers live for the whole process, so every test here shares the one log StartedLogFolder() starts, seeded
// with logs from earlier runs.
using test::ReadText;

std::filesystem::path StartedLogFolder() {
    return test::StartedLogFolder("log_tests");
}

// The fixture seeds project_n.log before Start, so only a line Quill wrote proves it opened that name.
TEST_CASE("the log file is created in a folder named outside the ANSI code page") {
    const std::filesystem::path directory = StartedLogFolder();
    PN_LOG_INFO("a line for the folder outside the ANSI code page");
    core::log::Root()->flush_log();

    CHECK(ReadText(directory / "project_n.log").find("a line for the folder outside the ANSI code page") != std::string::npos);
}

TEST_CASE("Start keeps the previous run's log as project_n.1.log") {
    CHECK(ReadText(StartedLogFolder() / "project_n.1.log") == "run 0");
}

TEST_CASE("Start keeps only the previous 9 runs' logs") {
    CHECK(ReadText(StartedLogFolder() / "project_n.9.log") == "run 8");
    CHECK_FALSE(std::filesystem::exists(StartedLogFolder() / "project_n.10.log"));
}

TEST_CASE("debug messages reach the log file") {
    const std::filesystem::path directory = StartedLogFolder();
    PN_LOG_DEBUG("a debug message");
    core::log::Root()->flush_log();

    CHECK(ReadText(directory / "project_n.log").find("a debug message") != std::string::npos);
}

} // namespace
