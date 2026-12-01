#pragma once

/// @file
/// @ingroup data
/// The settings file: `settings.yaml` in the per-user data folder.

#include "core/error.hpp"
#include "core/settings.hpp"

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace data {

/// The settings `yaml` holds; a setting it leaves out keeps its default. Fails on YAML that doesn't
/// parse, a document that isn't a map of settings, a window setting of the wrong type, or a window size outside
/// 320x200 to 16384x16384, naming the line.
/// A setting it doesn't know is ignored. Each of these keeps its default, with a line naming it added to `warnings`
/// when given: `language` that isn't `en` or `zh` (English); `damage_number_motion` that isn't `bounce` or `rise`
/// (bounce); `combined_damage_numbers`, `text_outline`, `text_shadow`, `edge_pan`, `reduce_motion` or
/// `reduce_flashing` that isn't a boolean (off, on, on, on, off, off); `text_scale` that isn't a number from 0.75 to 2
/// (1); `left_stick_dead_zone` or `right_stick_dead_zone` that isn't a number from 0.05 to 0.9 (0.2).
[[nodiscard]] std::expected<core::Settings, core::Error> ParseSettings(
    std::string_view yaml,
    std::vector<std::string>* warnings = nullptr
);

/// Writes `settings` to `path` as YAML that ParseSettings() reads back, with a comment on each setting.
[[nodiscard]] std::expected<void, core::Error> SaveSettings(const std::filesystem::path& path, const core::Settings& settings);

/// The settings in `path`. A missing file gives the defaults, written out so the player finds a file
/// to edit; a file that can't be read or parsed gives the defaults with a warning, and is left alone.
/// An unknown setting (a typo) is logged as a warning.
[[nodiscard]] core::Settings LoadSettings(const std::filesystem::path& path);

} // namespace data
