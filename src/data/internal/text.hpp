#pragma once

/// @file
/// @ingroup data
/// Checking the text a table holds before the game tries to draw it.

#include <optional>
#include <string>
#include <string_view>

namespace data::internal {

/// Why `text` can't be shown, or nothing: it holds a control character (NUL and the rest of C0, DEL, and C1), or isn't
/// well-formed UTF-8 (a stray or missing continuation byte, an overlong form, a surrogate, past U+10FFFF). The reason reads
/// after a subject: "holds U+001B, a control character", "isn't UTF-8 at byte 3".
[[nodiscard]] std::optional<std::string> TextFault(std::string_view text);

} // namespace data::internal
