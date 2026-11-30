#include "core/cxx23.hpp" // IWYU pragma: keep
#include "data/names.hpp"

#include <doctest/doctest.h>

namespace {

// A names table whose first surname's `zh` is `characters`, written as YAML (a quoted escape or raw bytes).
std::expected<core::Names, core::Error> NamesWith(std::string_view characters) {
    std::string text = "surnames:\n  - { pinyin: wang, zh: ";
    text += characters;
    text += " }\ngiven:\n  - { zh: 小, pinyin: xiao }\n";
    return data::ParseNames(text);
}

// The refusal of the table with `characters`, which must name `fault`.
void CheckFault(std::string_view characters, std::string_view fault) {
    const std::expected<core::Names, core::Error> names = NamesWith(characters);
    REQUIRE_FALSE(names.has_value());
    CHECK_MESSAGE(names.error().message.contains(std::format("has a zh that {}", fault)), names.error().message);
}

TEST_CASE("text the game can show passes, and each fault is named") {
    for (const std::string_view fine : { "Fox", "狐狸", "😀", R"("{name} Lv. {level}")" }) {
        const std::expected<core::Names, core::Error> names = NamesWith(fine);
        CHECK_MESSAGE(names.has_value(), fine);
    }

    CheckFault(R"("a\0b")", "holds U+0000, a control character");
    CheckFault(R"("\a")", "holds U+0007, a control character");
    CheckFault(R"("\n")", "holds U+000A, a control character");
    CheckFault(R"("\x7F")", "holds U+007F, a control character");
    CheckFault(R"("\x85")", "holds U+0085, a control character");
    CheckFault("\xFF", "isn't UTF-8 at byte 1");
    CheckFault("a\xC3", "isn't UTF-8 at byte 2");
    CheckFault("\xC0\xAF", "isn't UTF-8 at byte 1");
    CheckFault("\xE0\x80\xAF", "isn't UTF-8 at byte 1");
    CheckFault("\xF0\x80\x80\xAF", "isn't UTF-8 at byte 1");
    CheckFault("\xED\xA0\x80", "isn't UTF-8 at byte 1");
    CheckFault("\xF4\x90\x80\x80", "isn't UTF-8 at byte 1");
    CheckFault("ab\x80", "isn't UTF-8 at byte 3");
    CheckFault("\xE7\x8B\x41", "isn't UTF-8 at byte 3");
}

} // namespace
