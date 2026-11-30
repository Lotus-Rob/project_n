#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/ui_colours.hpp"
#include "data/strings.hpp"
#include "platform/paths.hpp"

#include <doctest/doctest.h>

namespace {

constexpr std::string_view STRINGS = R"yaml(cultivator_name:
  en: Cultivator
  zh: 修士
tablet_caption:
  en: Ask the Way
  zh: 问道
fox_name:
  en: Fox
  zh: 狐
label_stack:
  en: "{name} (+{count})"
  zh: "{name}（+{count}）"
)yaml";

// STRINGS and every string the code names beyond them, each "x" in both languages: a table to which nothing is missing.
std::string Everything() {
    std::string text{ STRINGS };
    for (std::size_t string = 4; string < core::STRINGS; ++string) {
        text += std::format("{}:\n  en: x\n  zh: x\n", core::STRING_NAMES.at(string));
    }
    return text;
}

// Everything() with `from` replaced by `replacement`.
std::string With(std::string_view from, std::string_view replacement) {
    std::string text = Everything();
    const std::size_t where = text.find(from);
    REQUIRE(where != std::string::npos);
    return text.replace(where, from.size(), replacement);
}

std::string ErrorFor(const std::string& strings) {
    const std::expected<core::Strings, core::Error> parsed = data::ParseStrings(strings);
    REQUIRE_FALSE(parsed.has_value());
    return parsed.error().message;
}

TEST_CASE("strings parse into each language") {
    const std::expected<core::Strings, core::Error> strings = data::ParseStrings(Everything());
    REQUIRE(strings.has_value());
    CHECK(strings->Text(core::StringId::CultivatorName, core::Language::English) == "Cultivator");
    CHECK(strings->Text(core::StringId::CultivatorName, core::Language::Chinese) == "修士");
    CHECK(strings->Text(core::StringId::TabletCaption, core::Language::Chinese) == "问道");
}

TEST_CASE("an unknown string or language is reported with its line, and the rest still parse") {
    std::vector<std::string> warnings;
    const std::expected<core::Strings, core::Error> strings =
        data::ParseStrings(With("  zh: 问道\n", "  zh: 问道\n  fr: Demander\nfarewell:\n  en: Bye\n  zh: 再见\n"), &warnings);
    REQUIRE(strings.has_value());
    REQUIRE(warnings.size() == 1);
    CHECK(warnings[0] == "strings line 7: tablet_caption has no language fr; it is ignored");
    // A name the code doesn't know is a data string now, not a warning.
    // Without it, the fallback's text ("x") fails the check.
    const core::StringId farewell = strings->Find("farewell").value_or(core::StringId::CultivatorName);
    CHECK(std::to_underlying(farewell) == core::STRINGS);
    CHECK(strings->Text(farewell, core::Language::English) == "Bye");
}

TEST_CASE("an entry no code names is kept as a data string, found by its key") {
    std::vector<std::string> warnings;
    const std::expected<core::Strings, core::Error> strings =
        data::ParseStrings(Everything() + "place_capital:\n  en: Azure Cloud City\n  zh: 青云城\n", &warnings);
    REQUIRE(strings.has_value());
    CHECK(warnings.empty());
    const core::StringId capital = strings->Find("place_capital").value_or(core::StringId::CultivatorName);
    CHECK(std::to_underlying(capital) == core::STRINGS);
    CHECK(strings->Text(capital, core::Language::English) == "Azure Cloud City");
    CHECK(strings->Text(capital, core::Language::Chinese) == "青云城");
}

TEST_CASE("data strings keep file order after the named ones") {
    const std::expected<core::Strings, core::Error> strings =
        data::ParseStrings("place_b:\n  en: B\n  zh: 乙\n" + Everything() + "place_a:\n  en: A\n  zh: 甲\n");
    REQUIRE(strings.has_value());
    const std::optional<u16> first = strings->Find("place_b").transform(std::to_underlying<core::StringId>);
    const std::optional<u16> second = strings->Find("place_a").transform(std::to_underlying<core::StringId>);
    CHECK(first == core::STRINGS);
    CHECK(second == core::STRINGS + 1);
}

TEST_CASE("a data string missing a language is refused, naming its line") {
    const std::string error = ErrorFor(Everything() + "place_capital:\n  en: Azure Cloud City\n");
    CHECK(error == std::format("strings line {}: place_capital has no zh", 14 + (3 * (core::STRINGS - 4))));
}

TEST_CASE("a string with a NUL, a control character or bytes that aren't UTF-8 is refused, naming its line") {
    constexpr u32 LINE = 2; // Everything() opens with cultivator_name's two languages
    const std::string nul = ErrorFor(With("en: Cultivator", R"(en: "a\0b")"));
    CHECK(nul == std::format("strings line {}: cultivator_name's en holds U+0000, a control character", LINE));
    const std::string bell = ErrorFor(With("zh: 修士", R"(zh: "a\ab")"));
    CHECK(bell == std::format("strings line {}: cultivator_name's zh holds U+0007, a control character", LINE + 1));
    // yaml-cpp passes raw bytes through untouched, so the check has to refuse them.
    const std::string stray = ErrorFor(With("en: Cultivator", "en: x\xFFy"));
    CHECK(stray == std::format("strings line {}: cultivator_name's en isn't UTF-8 at byte 2", LINE));
    const std::string cut = ErrorFor(With("zh: 修士", "zh: x\xC3"));
    CHECK(cut == std::format("strings line {}: cultivator_name's zh isn't UTF-8 at byte 2", LINE + 1));
}

TEST_CASE("a data string given twice is an error naming the second") {
    const std::string error = ErrorFor(Everything() + "place_a:\n  en: A\n  zh: 甲\nplace_a:\n  en: A\n  zh: 甲\n");
    CHECK(error == std::format("strings line {}: place_a is there twice", 16 + (3 * (core::STRINGS - 4))));
}

TEST_CASE("a data string past the table's cap is refused, naming its line") {
    constexpr std::size_t ROOM_FOR_ONE = core::STRINGS + 1;
    const std::string text = Everything() + "place_a:\n  en: A\n  zh: 甲\nplace_b:\n  en: B\n  zh: 乙\n";
    const std::expected<core::Strings, core::Error> one =
        data::ParseStrings(Everything() + "place_a:\n  en: A\n  zh: 甲\n", ROOM_FOR_ONE);
    REQUIRE(one.has_value());
    const std::expected<core::Strings, core::Error> two = data::ParseStrings(text, ROOM_FOR_ONE);
    REQUIRE_FALSE(two.has_value());
    CHECK(
        two.error().message ==
        std::format("strings line {}: too many strings: at most {}", 4 + (3 * core::STRINGS), ROOM_FOR_ONE)
    );
}

TEST_CASE("a typo of a named string leaves that one missing") {
    const std::string error = ErrorFor(With("fox_name:", "fox_nam:"));
    CHECK(error == "strings line 1: there is no fox_name");
}

TEST_CASE("a named string is found by its key") {
    const std::expected<core::Strings, core::Error> strings = data::ParseStrings(Everything());
    REQUIRE(strings.has_value());
    const std::optional<core::StringId> fox = strings->Find("fox_name");
    const std::optional<core::StringId> nope = strings->Find("nope");
    CHECK(fox == core::StringId::FoxName);
    CHECK_FALSE(nope.has_value());
}

// Each error is named before its CHECK: MSVC's C4866 refuses a temporary std::string inside one (tests/AGENTS.md).
TEST_CASE("a string the code names but the table lacks is an error") {
    const std::string error = ErrorFor(With("tablet_caption:\n  en: Ask the Way\n  zh: 问道\n", ""));
    CHECK(error == "strings line 1: there is no tablet_caption");
}

TEST_CASE("a string missing a language is an error naming its line") {
    const std::string error = ErrorFor(With("  zh: 修士\n", ""));
    CHECK(error == "strings line 2: cultivator_name has no zh");
}

TEST_CASE("a string given twice is an error naming the second") {
    const std::string error = ErrorFor(Everything() + "cultivator_name:\n  en: Again\n  zh: 再\n");
    CHECK(error == std::format("strings line {}: cultivator_name is there twice", 13 + (3 * (core::STRINGS - 4))));
}

TEST_CASE("a string's text that is empty or not text is an error naming its line") {
    const std::string empty = ErrorFor(With("en: Cultivator", "en: \"\""));
    const std::string list = ErrorFor(With("en: Cultivator", "en: [a, b]"));
    CHECK(empty == "strings line 2: cultivator_name's en isn't text");
    CHECK(list == "strings line 2: cultivator_name's en isn't text");
}

TEST_CASE("the strings table has the fox's name and the stack label in both languages") {
    const std::expected<core::Strings, core::Error> strings = data::ParseStrings(Everything());
    REQUIRE(strings.has_value());
    CHECK(strings->Text(core::StringId::FoxName, core::Language::English) == "Fox");
    CHECK(strings->Text(core::StringId::FoxName, core::Language::Chinese) == "狐");
    CHECK(strings->Text(core::StringId::LabelStack, core::Language::English) == "{name} (+{count})");
    CHECK(strings->Text(core::StringId::LabelStack, core::Language::Chinese) == "{name}（+{count}）");
}

TEST_CASE("the shipped strings table parses with no warning") {
    const std::expected<std::filesystem::path, core::Error> assets = platform::AssetsDirectory();
    REQUIRE(assets.has_value());
    std::vector<std::string> warnings;
    std::ifstream input{ *assets / "data" / "strings.yaml", std::ios::binary };
    const std::string text{ std::istreambuf_iterator<char>{ input }, std::istreambuf_iterator<char>{} };
    const std::expected<core::Strings, core::Error> strings = data::ParseStrings(text, &warnings);
    REQUIRE(strings.has_value());
    CHECK(warnings.empty());
    CHECK(strings->Text(core::StringId::FoxName, core::Language::English) == "Fox");
    CHECK(strings->Text(core::StringId::FoxName, core::Language::Chinese) == "狐");
    CHECK(strings->Text(core::StringId::LabelStack, core::Language::English) == "{name} (+{count})");
    CHECK(strings->Text(core::StringId::LabelStack, core::Language::Chinese) == "{name}（+{count}）");
}

TEST_CASE("every area and colour name reads in both languages") {
    const std::expected<std::filesystem::path, core::Error> assets = platform::AssetsDirectory();
    REQUIRE(assets.has_value());
    std::ifstream input{ *assets / "data" / "strings.yaml", std::ios::binary };
    const std::string text{ std::istreambuf_iterator<char>{ input }, std::istreambuf_iterator<char>{} };
    const std::expected<core::Strings, core::Error> strings = data::ParseStrings(text);
    REQUIRE(strings.has_value());
    for (const core::Language language : { core::Language::English, core::Language::Chinese }) {
        for (const core::ColourAreaInfo& area : core::COLOUR_AREA_INFO) {
            CHECK_FALSE(strings->Text(area.name, language).empty());
        }
        for (const core::UiColourInfo& colour : core::UI_COLOUR_INFO) {
            CHECK_FALSE(strings->Text(colour.name, language).empty());
        }
    }
    CHECK(strings->Text(core::StringId::ColourAreaHud, core::Language::English) == "HUD");
    CHECK(strings->Text(core::StringId::ColourQiBar, core::Language::Chinese) == "灵气条");
    CHECK(strings->Text(core::StringId::ColourSealGold, core::Language::English) == "Seal gold");
    CHECK(strings->Text(core::StringId::ColourSealGold, core::Language::Chinese) == "法印金");
    CHECK(strings->Text(core::StringId::ColourSealViolet, core::Language::English) == "Seal violet");
    CHECK(strings->Text(core::StringId::ColourSealViolet, core::Language::Chinese) == "法印紫");
}

TEST_CASE("the HUD strings fill their value") {
    constexpr i64 HEALTH = 300;
    constexpr i64 MOST = 400;
    constexpr i64 SECONDS = 2;
    const std::expected<std::filesystem::path, core::Error> assets = platform::AssetsDirectory();
    REQUIRE(assets.has_value());
    std::ifstream input{ *assets / "data" / "strings.yaml", std::ios::binary };
    const std::string text{ std::istreambuf_iterator<char>{ input }, std::istreambuf_iterator<char>{} };
    const std::expected<core::Strings, core::Error> strings = data::ParseStrings(text);
    REQUIRE(strings.has_value());
    const auto filled = [&strings](core::StringId string, core::Language language, i64 value, i64 most) {
        std::string into = "left over";
        core::FillValue(into, strings->Text(string, language), value, most);
        return into;
    };
    const std::string health = filled(core::StringId::Health, core::Language::English, HEALTH, MOST);
    const std::string healthZh = filled(core::StringId::Health, core::Language::Chinese, HEALTH, MOST);
    const std::string qiText = filled(core::StringId::Qi, core::Language::English, HEALTH, MOST);
    const std::string qiZh = filled(core::StringId::Qi, core::Language::Chinese, HEALTH, MOST);
    const std::string cooldown = filled(core::StringId::Cooldown, core::Language::English, SECONDS, 0);
    const std::string cooldownZh = filled(core::StringId::Cooldown, core::Language::Chinese, SECONDS, 0);
    CHECK(health == "Health 300/400");
    CHECK(healthZh == "生命 300/400");
    CHECK(qiText == "Qi 300/400");
    CHECK(qiZh == "气 300/400");
    CHECK(cooldown == "2s");
    CHECK(cooldownZh == "2秒");
    CHECK(strings->Text(core::StringId::NotEnoughQi, core::Language::Chinese) == "气不足");
    CHECK(strings->Text(core::StringId::KeyRightClick, core::Language::English) == "Right click");
    CHECK(strings->Text(core::StringId::FlyingSwords, core::Language::Chinese) == "飞剑");
}

} // namespace
