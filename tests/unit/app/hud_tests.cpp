#include "app/bindings.hpp"
#include "app/control_names.hpp"
#include "app/hud.hpp"
#include "core/abilities.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/frame.hpp"
#include "core/rect.hpp"
#include "core/strings.hpp"
#include "core/ui_colours.hpp"
#include "gfx/hud_draw.hpp"

#include <doctest/doctest.h>

namespace {

// The shipped layout (assets/data/effects.yaml, which a data test checks).
constexpr core::HudLayout HUD{};

constexpr u32 HEIGHT = 720;
constexpr f64 NOW = 1'000.0; // the render tick the HUD is built at
constexpr core::CasterView CASTER{
    .qi = 50,
    .qiMax = 100,
    .health = 300,
    .healthMax = 400,
    .readyTick = {},
    .loadout = { {
        core::AbilityKind::FireBolt,
        core::AbilityKind::PoisonLance,
        core::AbilityKind::Dash,
        core::AbilityKind::FlyingSwords,
        core::AbilityKind::None,
        core::AbilityKind::None,
        core::AbilityKind::None,
        core::AbilityKind::None,
    } },
};
constexpr std::size_t HEALTH_LINE = 0;
constexpr std::size_t QI_LINE = 1;
constexpr std::size_t FIRST_SLOT_LINE = 2;
constexpr std::size_t SPENDER_LINE = FIRST_SLOT_LINE + std::to_underlying(core::Slot::Spender);
constexpr std::size_t HEALTH_BAR = 0;
constexpr std::size_t QI_BAR = 1;

// The HUD's strings in both languages, as strings.yaml has them; every other string empty.
std::shared_ptr<const core::Strings> HudStrings() {
    auto strings = std::make_shared<core::Strings>();
    const auto set = [&strings](core::StringId string, std::string english, std::string chinese) {
        strings->text.at(std::to_underlying(string)) = { { std::move(english), std::move(chinese) } };
    };
    set(core::StringId::Health, "Health {value}/{max}", "生命 {value}/{max}");
    set(core::StringId::Qi, "Qi {value}/{max}", "气 {value}/{max}");
    set(core::StringId::NotEnoughQi, "Not enough Qi", "气不足");
    set(core::StringId::Cooldown, "{value}s", "{value}秒");
    set(core::StringId::SlotEmpty, "—", "—");
    set(core::StringId::KeyLeftClick, "Left click", "左键");
    set(core::StringId::KeyRightClick, "Right click", "右键");
    set(core::StringId::KeySpace, "Space", "空格");
    set(core::StringId::SlotLine, "{control}  {ability}  {cooldown}", "{control}  {ability}  {cooldown}");
    set(core::StringId::Key1, "1", "1");
    set(core::StringId::Key2, "2", "2");
    set(core::StringId::Key3, "3", "3");
    set(core::StringId::Key4, "4", "4");
    set(core::StringId::Key5, "5", "5");
    set(core::StringId::FireBolt, "Fire Bolt", "火弹");
    set(core::StringId::PoisonLance, "Poison Lance", "毒枪");
    set(core::StringId::Dash, "Dash", "疾步");
    set(core::StringId::FlyingSwords, "Flying Swords", "飞剑");
    set(core::StringId::DateLine, "Month {month}, day {day}", "{month}月{day}日");
    set(core::StringId::Paused, "Paused", "暂停");
    set(core::StringId::NoticeSaved, "Saved", "已保存");
    set(core::StringId::NoticeSaveFailed, "Couldn't save: {reason}", "无法保存：{reason}");
    set(core::StringId::NoticeLoadFailed, "Couldn't load: {reason}", "无法读取：{reason}");
    set(core::StringId::NoticeLoadedBackup, "Loaded the backup save", "已读取备份存档");
    set(core::StringId::KeyEscape, "Esc", "Esc");
    set(core::StringId::PadStartPlayStation, "Options", "Options");
    set(core::StringId::QuitConfirm, "Press {control} again to quit", "再按{control}退出游戏");
    set(core::StringId::ReasonDiskFull, "the disk is full", "磁盘已满");
    set(core::StringId::ReasonNoSave, "there is no save", "没有存档");
    set(core::StringId::ReasonOtherVersion, "the save is from another version of the game", "存档来自另一版本的游戏");
    return strings;
}

struct Built {
    std::vector<gfx::HudLine> lines;
    std::vector<gfx::HudBar> bars;
};

Built Build(app::Hud& hud, const core::CasterView& caster = CASTER, f64 renderTick = NOW) {
    Built built;
    hud.Build(caster, renderTick, HEIGHT, built.lines, built.bars);
    return built;
}

app::Hud English(const core::UiColours& colours = {}) {
    return app::Hud(HudStrings(), { .language = core::Language::English }, colours);
}

// CASTER with its spender cooling down for a few seconds more.
core::CasterView SpenderCooling() {
    constexpr u64 SECONDS = 180;
    core::CasterView cooling = CASTER;
    cooling.readyTick.at(std::to_underlying(core::Slot::Spender)) = static_cast<u64>(NOW) + SECONDS;
    return cooling;
}

// The texts of `lines`, copied out.
std::vector<std::string> Texts(const std::vector<gfx::HudLine>& lines) {
    std::vector<std::string> texts;
    texts.reserve(lines.size());
    for (const gfx::HudLine& line : lines) {
        texts.emplace_back(line.text);
    }
    return texts;
}

TEST_CASE("the HUD shows the health bar, the Qi bar and every slot in order") {
    app::Hud hud = English();
    const Built built = Build(hud);
    const std::vector<std::string> expected{
        "Health 300/400",
        "Qi 50/100",
        "Left click  Fire Bolt",
        "Right click  Poison Lance",
        "Space  Dash",
        "1  Flying Swords",
        "2  —",
        "3  —",
        "4  —",
        "5  —",
    };
    CHECK(Texts(built.lines) == expected);
    REQUIRE(built.bars.size() == 2);
    const gfx::HudBar& health = built.bars.at(HEALTH_BAR);
    const gfx::HudBar& qiBar = built.bars.at(QI_BAR);
    for (const gfx::HudBar& bar : built.bars) {
        CHECK(bar.topLeft.x == HUD.margin);
        CHECK(bar.size.x == HUD.barWidth);
        CHECK(bar.size.y == HUD.barHeight);
    }
    // Top to bottom: the health bar, the Qi bar, then the slots, the last 16 pixels over the bottom.
    CHECK(health.topLeft.y + health.size.y < qiBar.topLeft.y);
    CHECK(qiBar.topLeft.y + qiBar.size.y <= built.lines.at(FIRST_SLOT_LINE).topLeft.y);
    for (std::size_t line = FIRST_SLOT_LINE; line < built.lines.size(); ++line) {
        CAPTURE(line);
        CHECK(built.lines.at(line).topLeft.x == HUD.margin);
        if (line > FIRST_SLOT_LINE) {
            CHECK(built.lines.at(line).topLeft.y == built.lines.at(line - 1).topLeft.y + HUD.lineHeight);
        }
    }
    CHECK(built.lines.back().topLeft.y + HUD.lineHeight == static_cast<f32>(HEIGHT) - HUD.margin);
    // Each bar's words are written on it.
    for (const auto& [line, bar] : { std::pair{ HEALTH_LINE, health }, std::pair{ QI_LINE, qiBar } }) {
        const gfx::HudLine& text = built.lines.at(line);
        CHECK(text.topLeft.x > bar.topLeft.x);
        CHECK(text.topLeft.x < bar.topLeft.x + bar.size.x);
        CHECK(text.topLeft.y < bar.topLeft.y + bar.size.y);
        CHECK(text.topLeft.y + HUD.lineHeight > bar.topLeft.y);
    }
}

TEST_CASE("the HUD's slot lines name the controls it was given") {
    app::Hud hud = English();
    app::SlotControlNames controls =
        app::SlotControls(app::Bindings{}, platform::Device::Keyboard, platform::GamepadFamily::Other);
    controls.at(std::to_underlying(core::Slot::Generator)) = core::StringId::KeySpace;
    hud.SetSlotControls(controls);
    const Built built = Build(hud);
    CHECK(built.lines.at(FIRST_SLOT_LINE).text == "Space  Fire Bolt");
    CHECK(built.lines.at(SPENDER_LINE).text == "Right click  Poison Lance");
}

TEST_CASE("each bar's fill is as long as its value, with the value written on it") {
    constexpr core::CasterView WOUNDED{ .qi = 25, .qiMax = 100, .health = 0, .healthMax = 400 };
    constexpr core::CasterView OVERFULL{ .qi = 150, .qiMax = 100, .health = 400, .healthMax = 400 };
    constexpr core::CasterView EMPTY{ .qi = 0, .qiMax = 0, .health = 0, .healthMax = 0 };
    constexpr f32 QUARTER = 0.25F;
    app::Hud hud = English();
    const Built wounded = Build(hud, WOUNDED);
    CHECK(wounded.bars.at(HEALTH_BAR).fraction == 0.0F);
    CHECK(wounded.bars.at(QI_BAR).fraction == QUARTER);
    CHECK(wounded.lines.at(HEALTH_LINE).text == "Health 0/400");
    CHECK(wounded.lines.at(QI_LINE).text == "Qi 25/100");
    const Built overfull = Build(hud, OVERFULL);
    CHECK(overfull.bars.at(HEALTH_BAR).fraction == 1.0F);
    CHECK(overfull.bars.at(QI_BAR).fraction == 1.0F);
    CHECK(overfull.lines.at(QI_LINE).text == "Qi 150/100");
    const Built empty = Build(hud, EMPTY); // no most: nothing to fill, and no division by it
    CHECK(empty.bars.at(HEALTH_BAR).fraction == 0.0F);
    CHECK(empty.bars.at(QI_BAR).fraction == 0.0F);
}

TEST_CASE("a slot cooling down shows its seconds left, rounded up") {
    constexpr core::UiColours COLOURS{};
    constexpr u64 TWO_SECONDS_LESS_A_TICK = 119;
    constexpr u64 ONE_SECOND = 60;
    app::Hud hud = English(COLOURS);
    core::CasterView cooling = CASTER;
    cooling.readyTick.at(std::to_underlying(core::Slot::Spender)) = static_cast<u64>(NOW) + TWO_SECONDS_LESS_A_TICK;
    const Built built = Build(hud, cooling);
    CHECK(built.lines.at(SPENDER_LINE).text == "Right click  Poison Lance  2s");
    CHECK(built.lines.at(SPENDER_LINE).colour == COLOURS.Of(core::UiColour::HudCooling));
    CHECK(built.lines.at(SPENDER_LINE - 1).colour == COLOURS.Of(core::UiColour::HudText));

    const Built second = Build(hud, cooling, NOW + ONE_SECOND - 1.0 + 0.5);
    CHECK(second.lines.at(SPENDER_LINE).text == "Right click  Poison Lance  1s");
    // Ready at its tick: no longer cooling.
    const Built ready = Build(hud, cooling, NOW + static_cast<f64>(TWO_SECONDS_LESS_A_TICK));
    CHECK(ready.lines.at(SPENDER_LINE).text == "Right click  Poison Lance");
    CHECK(ready.lines.at(SPENDER_LINE).colour == COLOURS.Of(core::UiColour::HudText));
}

TEST_CASE("too little Qi shows the words for a second") {
    constexpr core::UiColours COLOURS{};
    constexpr f64 SECOND = 60.0;
    constexpr f64 JUST_BEFORE = 0.01;
    app::Hud hud = English(COLOURS);
    const core::Event refused{ .tick = static_cast<u64>(NOW),
                               .kind = core::EventKind::NotEnoughQi,
                               .value = std::to_underlying(core::Slot::Special1) };
    hud.Play(refused, NOW);
    const Built warned = Build(hud, CASTER, NOW + SECOND - JUST_BEFORE);
    CHECK(warned.lines.at(QI_LINE).text == "Not enough Qi");
    CHECK(warned.lines.at(QI_LINE).colour == COLOURS.Of(core::UiColour::HudWarning));
    const Built after = Build(hud, CASTER, NOW + SECOND);
    CHECK(after.lines.at(QI_LINE).text == "Qi 50/100");
    CHECK(after.lines.at(QI_LINE).colour == COLOURS.Of(core::UiColour::HudText));

    // A new timeline forgets the words; other events say nothing.
    hud.Play(refused, NOW);
    hud.Clear();
    CHECK(Build(hud).lines.at(QI_LINE).text == "Qi 50/100");
    hud.Play({ .tick = static_cast<u64>(NOW), .kind = core::EventKind::Hit }, NOW);
    hud.Play({ .tick = static_cast<u64>(NOW), .kind = core::EventKind::UseEnded }, NOW);
    CHECK(Build(hud).lines.at(QI_LINE).text == "Qi 50/100");
}

TEST_CASE("the HUD reads in Chinese with the language set") {
    constexpr u64 TWO_SECONDS = 120;
    app::Hud hud(HudStrings(), { .language = core::Language::Chinese }, core::UiColours{});
    core::CasterView cooling = CASTER;
    cooling.readyTick.at(std::to_underlying(core::Slot::Generator)) = static_cast<u64>(NOW) + TWO_SECONDS;
    const Built built = Build(hud, cooling);
    CHECK(built.lines.at(HEALTH_LINE).text == "生命 300/400");
    CHECK(built.lines.at(QI_LINE).text == "气 50/100");
    CHECK(built.lines.at(FIRST_SLOT_LINE).text == "左键  火弹  2秒");
    CHECK(built.lines.at(SPENDER_LINE).text == "右键  毒枪");
    CHECK(built.lines.back().text == "5  —");
    hud.Play({ .kind = core::EventKind::NotEnoughQi }, NOW);
    CHECK(Build(hud).lines.at(QI_LINE).text == "气不足");
}

TEST_CASE("the HUD grows with the text size, 16 pixels in from the edges") {
    constexpr f32 DOUBLE = 2.0F;
    app::Hud hud(HudStrings(), { .language = core::Language::English, .scale = DOUBLE }, core::UiColours{});
    const Built built = Build(hud);
    CHECK(built.bars.at(HEALTH_BAR).topLeft.x == HUD.margin);
    CHECK(built.bars.at(HEALTH_BAR).size.x == HUD.barWidth * DOUBLE);
    CHECK(built.bars.at(HEALTH_BAR).size.y == HUD.barHeight * DOUBLE);
    CHECK(built.lines.back().topLeft.y + (HUD.lineHeight * DOUBLE) == static_cast<f32>(HEIGHT) - HUD.margin);
}

TEST_CASE("the HUD follows the target's height: the same layout, moved down with its bottom") {
    constexpr u32 TALLER = 1'080;
    constexpr f32 DOWN = static_cast<f32>(TALLER - HEIGHT);
    app::Hud hud = English();
    const Built shorter = Build(hud);
    Built taller;
    hud.Build(CASTER, NOW, TALLER, taller.lines, taller.bars);
    REQUIRE(taller.lines.size() == shorter.lines.size());
    REQUIRE(taller.bars.size() == shorter.bars.size());
    for (std::size_t line = 0; line < taller.lines.size(); ++line) {
        CAPTURE(line);
        CHECK(taller.lines.at(line).topLeft.x == shorter.lines.at(line).topLeft.x);
        CHECK(taller.lines.at(line).topLeft.y == shorter.lines.at(line).topLeft.y + DOWN);
    }
    for (std::size_t bar = 0; bar < taller.bars.size(); ++bar) {
        CAPTURE(bar);
        CHECK(taller.bars.at(bar).topLeft.x == HUD.margin);
        CHECK(taller.bars.at(bar).topLeft.y == shorter.bars.at(bar).topLeft.y + DOWN);
    }
    CHECK(taller.lines.back().topLeft.y + HUD.lineHeight == static_cast<f32>(TALLER) - HUD.margin);
}

// A HUD table: each colour the HUD reads, distinct, starting from `first`.
core::UiColours HudColours(u32 first) {
    core::UiColours colours;
    u32 next = first;
    for (const core::UiColour colour : { core::UiColour::HealthBar,
                                         core::UiColour::QiBar,
                                         core::UiColour::BarBackground,
                                         core::UiColour::HudText,
                                         core::UiColour::HudCooling,
                                         core::UiColour::HudWarning,
                                         core::UiColour::TextInk }) {
        colours.Set(colour, next++);
    }
    return colours;
}

// CHECKs that `built`, a HUD with its spender cooling and the Qi warning showing, wears `colours`.
void CheckWears(const Built& built, const core::UiColours& colours) {
    CHECK(built.bars.at(HEALTH_BAR).fill == colours.Of(core::UiColour::HealthBar));
    CHECK(built.bars.at(QI_BAR).fill == colours.Of(core::UiColour::QiBar));
    CHECK(built.bars.at(HEALTH_BAR).background == colours.Of(core::UiColour::BarBackground));
    CHECK(built.bars.at(QI_BAR).background == colours.Of(core::UiColour::BarBackground));
    CHECK(built.lines.at(HEALTH_LINE).colour == colours.Of(core::UiColour::HudText));
    CHECK(built.lines.at(QI_LINE).colour == colours.Of(core::UiColour::HudWarning));
    CHECK(built.lines.at(SPENDER_LINE).colour == colours.Of(core::UiColour::HudCooling));
    for (std::size_t line = FIRST_SLOT_LINE; line < built.lines.size(); ++line) {
        if (line != SPENDER_LINE) {
            CAPTURE(line);
            CHECK(built.lines.at(line).colour == colours.Of(core::UiColour::HudText));
        }
    }
}

TEST_CASE("the HUD's lines and bars take the table's colours, and a new table recolours them at once") {
    constexpr u32 FIRST = 0xFF00'0001U;
    constexpr u32 OTHERS = 0xFF00'0101U;
    const core::UiColours colours = HudColours(FIRST);
    const core::UiColours others = HudColours(OTHERS);
    app::Hud hud = English(colours);
    hud.Play({ .kind = core::EventKind::NotEnoughQi }, NOW);
    CheckWears(Build(hud, SpenderCooling()), colours);
    hud.SetColours(others);
    CheckWears(Build(hud, SpenderCooling()), others);
}

TEST_CASE("with the outline and the shadow off, the slot lines take the ink, a cooling one faded; the bars' words don't") {
    constexpr u32 FIRST = 0xFF00'0001U;
    constexpr u32 OTHERS = 0xFF00'0101U;
    const core::UiColours colours = HudColours(FIRST);
    app::Hud hud(HudStrings(), { .language = core::Language::English, .outline = false, .shadow = false }, colours);
    const auto check = [&hud](const core::UiColours& table) {
        const Built built = Build(hud, SpenderCooling());
        const u32 ink = table.Of(core::UiColour::TextInk);
        CHECK(built.lines.at(HEALTH_LINE).colour == table.Of(core::UiColour::HudText)); // on its bar
        CHECK(built.lines.at(QI_LINE).colour == table.Of(core::UiColour::HudText));
        CHECK(built.lines.at(SPENDER_LINE).colour == core::ScaledColour(ink, HUD.coolingInkOpacity));
        CHECK(built.lines.at(SPENDER_LINE).text == "Right click  Poison Lance  3s"); // still its seconds
        for (std::size_t line = FIRST_SLOT_LINE; line < built.lines.size(); ++line) {
            if (line != SPENDER_LINE) {
                CAPTURE(line);
                CHECK(built.lines.at(line).colour == ink);
            }
        }
    };
    check(colours);
    hud.SetColours(HudColours(OTHERS));
    check(HudColours(OTHERS));

    // Either one on, the light colours stay, as the labels' do.
    hud.SetTextOptions({ .language = core::Language::English, .outline = true, .shadow = false });
    const Built outlined = Build(hud, SpenderCooling());
    CHECK(outlined.lines.at(FIRST_SLOT_LINE).colour == HudColours(OTHERS).Of(core::UiColour::HudText));
    CHECK(outlined.lines.at(SPENDER_LINE).colour == HudColours(OTHERS).Of(core::UiColour::HudCooling));
}

TEST_CASE("with the outline and the shadow off, the slot lines' ink is as opaque as the HUD's text, as a label's is") {
    constexpr u32 FIRST = 0xFF00'0001U;
    constexpr u32 HALF_OPAQUE_TEXT = 0x8080'8080U;
    core::UiColours colours = HudColours(FIRST);
    colours.Set(core::UiColour::HudText, HALF_OPAQUE_TEXT);
    app::Hud hud(HudStrings(), { .language = core::Language::English, .outline = false, .shadow = false }, colours);
    const Built built = Build(hud, SpenderCooling());
    const u32 ink = core::ScaledColour(colours.Of(core::UiColour::TextInk), core::OpacityOf(HALF_OPAQUE_TEXT));
    CHECK(built.lines.at(FIRST_SLOT_LINE).colour == ink);
    CHECK(built.lines.at(SPENDER_LINE).colour == core::ScaledColour(ink, HUD.coolingInkOpacity));
    CHECK(built.lines.at(HEALTH_LINE).colour == HALF_OPAQUE_TEXT); // on its bar, the text's own colour
}

TEST_CASE("new effects move and resize the HUD at its next build, keeping the warning that is playing") {
    constexpr f32 WIDE = 300.0F;
    constexpr f32 MARGIN = 40.0F;
    constexpr f32 TALLER_LINES = 2.0F;
    constexpr f64 LONG_WARNING = 5.0;
    constexpr f64 FOUR_SECONDS = 240.0;
    app::Hud hud = English();
    hud.Play({ .kind = core::EventKind::NotEnoughQi }, NOW);
    core::Effects tuned;
    tuned.hud.barWidth = WIDE;
    tuned.hud.margin = MARGIN;
    tuned.hud.lineHeight = HUD.lineHeight * TALLER_LINES;
    hud.SetEffects(tuned);
    const Built built = Build(hud);
    CHECK(built.bars.at(HEALTH_BAR).size.x == WIDE);
    CHECK(built.bars.at(HEALTH_BAR).topLeft.x == MARGIN);
    CHECK(built.lines.back().topLeft.y + tuned.hud.lineHeight == static_cast<f32>(HEIGHT) - MARGIN);
    CHECK(built.lines.at(QI_LINE).text == "Not enough Qi");

    tuned.hud.notEnoughQiSeconds = LONG_WARNING;
    hud.SetEffects(tuned);
    CHECK(Build(hud, CASTER, NOW + FOUR_SECONDS).lines.at(QI_LINE).text == "Qi 50/100"); // set at the refusal's own time
    hud.Play({ .kind = core::EventKind::NotEnoughQi }, NOW);
    CHECK(Build(hud, CASTER, NOW + FOUR_SECONDS).lines.at(QI_LINE).text == "Not enough Qi");
}

// Month 3, day 12 as the player reads them: the clock counts from 0.
constexpr core::CalendarView MARCH_TWELFTH{ .month = 2, .day = 11 };
constexpr core::CalendarView FIRST_DAY{ .month = 0, .day = 0 };
constexpr core::CalendarView LAST_DAY_OF_THE_FOURTEENTH_MONTH{ .month = 13, .day = 29 };
// Whether the game is paused, as the snapshot says.
constexpr bool PAUSED = true;
constexpr bool RUNNING = false;
constexpr u32 WIDTH = 1280;

/// A text width below the date line's least box, whatever the text.
f32 Narrow(std::string_view /*text*/) {
    return 0.0F;
}

TEST_CASE("the date line shows the month and day in each language") {
    std::vector<gfx::HudLine> lines;
    app::Hud english = English();
    english.BuildDate(MARCH_TWELFTH, RUNNING, WIDTH, Narrow, lines);
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().text == "Month 3, day 12");
    CHECK(lines.front().alignRight);
    CHECK(lines.front().topLeft.y == HUD.dateInset);

    lines.clear();
    app::Hud chinese(HudStrings(), { .language = core::Language::Chinese }, core::UiColours{});
    chinese.BuildDate(MARCH_TWELFTH, RUNNING, WIDTH, Narrow, lines);
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().text == "3月12日");

    // The first day of the first month, and a later year's month, read as plain numbers.
    lines.clear();
    english.BuildDate(FIRST_DAY, RUNNING, WIDTH, Narrow, lines);
    CHECK(lines.front().text == "Month 1, day 1");
    lines.clear();
    english.BuildDate(LAST_DAY_OF_THE_FOURTEENTH_MONTH, RUNNING, WIDTH, Narrow, lines);
    CHECK(lines.front().text == "Month 14, day 30");
}

TEST_CASE("a scene without a date line shows Paused while paused, and nothing while running") {
    std::vector<gfx::HudLine> lines;
    app::Hud english = English();
    english.BuildPauseMark(RUNNING, WIDTH, Narrow, lines);
    CHECK(lines.empty());
    CHECK_FALSE(english.PauseMarkArea().has_value());
    english.BuildPauseMark(PAUSED, WIDTH, Narrow, lines);
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().text == "Paused");
    CHECK(english.PauseMarkArea().has_value());
    lines.clear();
    english.BuildPauseMark(RUNNING, WIDTH, Narrow, lines);
    CHECK(lines.empty());
    CHECK_FALSE(english.PauseMarkArea().has_value());
    app::Hud chinese(HudStrings(), { .language = core::Language::Chinese }, core::UiColours{});
    chinese.BuildPauseMark(PAUSED, WIDTH, Narrow, lines);
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().text == "暂停");
}

TEST_CASE("the pause mark sits where the date line does and never on the notice's row") {
    app::Hud hud = English();
    std::vector<gfx::HudLine> dateLines;
    hud.BuildDate(MARCH_TWELFTH, RUNNING, WIDTH, Narrow, dateLines);
    std::vector<gfx::HudLine> markLines;
    hud.BuildPauseMark(PAUSED, WIDTH, Narrow, markLines);
    REQUIRE(markLines.size() == 1);
    CHECK(markLines.front().topLeft.x == dateLines.front().topLeft.x);
    CHECK(markLines.front().topLeft.y == dateLines.front().topLeft.y);
    CHECK(markLines.front().colour == dateLines.front().colour);
    CHECK(markLines.front().alignRight);
    CHECK(hud.PauseMarkArea() == hud.DateLineArea());
    std::vector<gfx::HudLine> notice;
    hud.BuildNotice({ .serial = 1, .kind = core::NoticeKind::Saved }, 0, WIDTH, Narrow, notice);
    REQUIRE_FALSE(notice.empty());
    CHECK(notice.front().topLeft.y >= hud.PauseMarkArea().value_or(core::Rect{}).max.y);
}

TEST_CASE("the area a click pauses by is the mark's while it shows, else the date line's") {
    std::vector<gfx::HudLine> lines;
    app::Hud hud = English();
    CHECK_FALSE(hud.PauseArea().has_value());
    hud.BuildDate(MARCH_TWELFTH, RUNNING, WIDTH, Narrow, lines);
    hud.BuildPauseMark(RUNNING, WIDTH, Narrow, lines);
    REQUIRE(hud.PauseArea().has_value());
    CHECK(hud.PauseArea() == hud.DateLineArea());
    hud.BuildDate(std::nullopt, RUNNING, WIDTH, Narrow, lines);
    hud.BuildPauseMark(PAUSED, WIDTH, Narrow, lines);
    REQUIRE(hud.PauseArea().has_value());
    CHECK(hud.PauseArea() == hud.PauseMarkArea());
    hud.BuildPauseMark(RUNNING, WIDTH, Narrow, lines);
    CHECK_FALSE(hud.PauseArea().has_value());
}

TEST_CASE("the pause mark's click lands in the box the mark was built with") {
    std::vector<gfx::HudLine> lines;
    app::Hud hud = English();
    hud.BuildPauseMark(PAUSED, WIDTH, Narrow, lines);
    const core::Rect box = hud.PauseMarkArea().value_or(core::Rect{});
    const core::Vec2 inside{ .x = box.min.x + 1.0F, .y = box.min.y + 1.0F };
    const std::optional<core::Action> click =
        app::PauseClick(app::Control::Primary, platform::Device::Mouse, inside, hud.PauseArea());
    REQUIRE(click.has_value());
    CHECK(click.value_or(core::Action{}).kind == core::ActionKind::TogglePause);
    const core::Vec2 left{ .x = box.min.x - 1.0F, .y = box.min.y + 1.0F };
    CHECK_FALSE(app::PauseClick(app::Control::Primary, platform::Device::Mouse, left, hud.PauseArea()).has_value());
}

TEST_CASE("a paused frame measures the pause mark once, and again when the width changes") {
    std::size_t measured = 0;
    const app::TextWidth counting = [&measured](std::string_view /*text*/) {
        ++measured;
        return 0.0F;
    };
    std::vector<gfx::HudLine> lines;
    app::Hud hud = English();
    hud.BuildPauseMark(PAUSED, WIDTH, counting, lines);
    CHECK(measured == 1);
    hud.BuildPauseMark(PAUSED, WIDTH, counting, lines);
    CHECK(measured == 1);
    CHECK(lines.size() == 2);
    hud.BuildPauseMark(PAUSED, WIDTH + 1, counting, lines);
    CHECK(measured == 2);
    hud.SetTextOptions({ .language = core::Language::English, .scale = 2.0F });
    hud.BuildPauseMark(PAUSED, WIDTH + 1, counting, lines);
    CHECK(measured == 3);
    hud.BuildPauseMark(PAUSED, WIDTH + 1, counting, lines);
    CHECK(measured == 3);
    hud.SetTextOptions({ .language = core::Language::Chinese, .scale = 2.0F });
    hud.BuildPauseMark(PAUSED, WIDTH + 1, counting, lines);
    CHECK(measured == 4);
}

TEST_CASE("the date line marks a paused game") {
    std::vector<gfx::HudLine> lines;
    app::Hud english = English();
    english.BuildDate(MARCH_TWELFTH, PAUSED, WIDTH, Narrow, lines);
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().text == "Month 3, day 12  Paused");
    lines.clear();
    app::Hud chinese(HudStrings(), { .language = core::Language::Chinese }, core::UiColours{});
    chinese.BuildDate(MARCH_TWELFTH, PAUSED, WIDTH, Narrow, lines);
    CHECK(lines.front().text == "3月12日  暂停");
}

TEST_CASE("no date line outside the world map") {
    std::vector<gfx::HudLine> lines;
    app::Hud hud = English();
    hud.BuildDate(MARCH_TWELFTH, RUNNING, WIDTH, Narrow, lines);
    REQUIRE(hud.DateLineArea().has_value());
    lines.clear();
    hud.BuildDate(std::nullopt, RUNNING, WIDTH, Narrow, lines);
    CHECK(lines.empty());
    CHECK_FALSE(hud.DateLineArea().has_value());
    CHECK_FALSE(English().DateLineArea().has_value()); // before any build
}

TEST_CASE("the date line's area sits at the top right and grows with the text scale") {
    constexpr f32 DOUBLE = 2.0F;
    std::vector<gfx::HudLine> lines;
    app::Hud hud = English();
    hud.BuildDate(MARCH_TWELFTH, RUNNING, WIDTH, Narrow, lines);
    REQUIRE(hud.DateLineArea().has_value());
    const core::Rect area = hud.DateLineArea().value_or(core::Rect{});
    CHECK(area.max.x == static_cast<f32>(WIDTH) - HUD.dateInset);
    CHECK(area.min.y == HUD.dateInset);
    CHECK(area.max.x - area.min.x == HUD.dateWidth);
    CHECK(area.max.y - area.min.y == HUD.lineHeight);
    CHECK(lines.front().topLeft.x == area.max.x);

    app::Hud big(HudStrings(), { .language = core::Language::English, .scale = DOUBLE }, core::UiColours{});
    lines.clear();
    big.BuildDate(MARCH_TWELFTH, RUNNING, WIDTH, Narrow, lines);
    REQUIRE(big.DateLineArea().has_value());
    const core::Rect larger = big.DateLineArea().value_or(core::Rect{});
    CHECK(larger.max.x - larger.min.x == HUD.dateWidth * DOUBLE);
    CHECK(larger.max.y - larger.min.y == HUD.lineHeight * DOUBLE);
    CHECK(larger.max.x == area.max.x);
}

TEST_CASE("the date line's area widens to a text wider than its least box") {
    // Wider than the least box: a long month number, another language or a large text scale.
    constexpr f32 WIDE_TEXT = HUD.dateWidth + 100.0F;
    std::vector<std::string> measured;
    const app::TextWidth wide = [&measured](std::string_view text) {
        measured.emplace_back(text);
        return WIDE_TEXT;
    };
    std::vector<gfx::HudLine> lines;
    app::Hud hud = English();
    hud.BuildDate(MARCH_TWELFTH, PAUSED, WIDTH, wide, lines);
    REQUIRE(hud.DateLineArea().has_value());
    const core::Rect area = hud.DateLineArea().value_or(core::Rect{});
    CHECK(area.max.x - area.min.x == WIDE_TEXT);
    CHECK(area.max.x == static_cast<f32>(WIDTH) - HUD.dateInset); // still ending where the text ends
    CHECK(measured == std::vector<std::string>{ "Month 3, day 12  Paused" });
}

constexpr u64 SECOND_NS = 1'000'000'000;
constexpr core::Notice SAVED{ .serial = 1, .kind = core::NoticeKind::Saved };

// The lines the notice shows at wall time `nowNs`.
std::vector<gfx::HudLine> NoticeAt(app::Hud& hud, const core::Notice& notice, u64 nowNs) {
    std::vector<gfx::HudLine> lines;
    hud.BuildNotice(notice, nowNs, WIDTH, Narrow, lines);
    return lines;
}

TEST_CASE("a notice shows for its seconds of wall time, then goes") {
    constexpr u64 START = 50 * SECOND_NS;
    constexpr u64 BEFORE_END = START + (39 * SECOND_NS / 10);
    constexpr u64 AFTER_END = START + (41 * SECOND_NS / 10);
    app::Hud hud = English();
    const std::vector<gfx::HudLine> first = NoticeAt(hud, SAVED, START);
    REQUIRE(first.size() == 1);
    CHECK(first.front().text == "Saved");
    CHECK(first.front().topLeft.y == HUD.dateInset + HUD.lineHeight); // the row under the date line's
    CHECK(NoticeAt(hud, SAVED, BEFORE_END).size() == 1);
    CHECK(NoticeAt(hud, SAVED, AFTER_END).empty());
}

TEST_CASE("a notice drawn is over once its seconds of wall time pass, and none is over while the prompt covers it") {
    constexpr u64 START = 50 * SECOND_NS;
    constexpr u64 BEFORE_END = START + (39 * SECOND_NS / 10);
    constexpr u64 AFTER_END = START + (41 * SECOND_NS / 10);
    app::Hud hud = English();
    CHECK_FALSE(hud.NoticeOver(AFTER_END)); // none drawn yet
    REQUIRE(NoticeAt(hud, SAVED, START).size() == 1);
    CHECK_FALSE(hud.NoticeOver(BEFORE_END));
    CHECK(hud.NoticeOver(AFTER_END));
    REQUIRE(NoticeAt(hud, SAVED, AFTER_END).empty());
    CHECK_FALSE(hud.NoticeOver(AFTER_END + SECOND_NS)); // the frame that dropped it drew none
    app::Hud covered = English();
    REQUIRE(NoticeAt(covered, SAVED, START).size() == 1);
    std::vector<gfx::HudLine> prompt;
    covered.BuildQuitPrompt(core::StringId::KeyEscape, WIDTH, Narrow, prompt);
    CHECK_FALSE(covered.NoticeOver(AFTER_END)); // it gets its full time again once the prompt is gone
}

TEST_CASE("the quit prompt names its control on the notice's row") {
    constexpr f32 GLYPH_WIDTH = 10.0F;
    const auto perCharacter = [](std::string_view text) { return static_cast<f32>(text.size()) * GLYPH_WIDTH; };
    app::Hud hud = English();
    std::vector<gfx::HudLine> lines;
    hud.BuildQuitPrompt(core::StringId::KeyEscape, WIDTH, perCharacter, lines);
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().text == "Press Esc again to quit");
    CHECK(lines.front().topLeft.y == HUD.dateInset + HUD.lineHeight);
    CHECK(lines.front().topLeft.x == (static_cast<f32>(WIDTH) - (23.0F * GLYPH_WIDTH)) / 2.0F);
    // A notice of the same text lands where the prompt does: one layout draws both.
    std::vector<gfx::HudLine> saved;
    app::Hud other = English();
    other.BuildNotice(SAVED, 0, WIDTH, perCharacter, saved);
    REQUIRE(saved.size() == 1);
    CHECK(saved.front().topLeft.y == lines.front().topLeft.y);
    CHECK(saved.front().colour == lines.front().colour);
}

TEST_CASE("the quit prompt follows the control's name and the language") {
    app::Hud hud = English();
    std::vector<gfx::HudLine> lines;
    hud.BuildQuitPrompt(core::StringId::KeyEscape, WIDTH, Narrow, lines);
    lines.clear();
    hud.BuildQuitPrompt(core::StringId::PadStartPlayStation, WIDTH, Narrow, lines);
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().text == "Press Options again to quit");
    app::Hud chinese(HudStrings(), { .language = core::Language::Chinese }, {});
    lines.clear();
    chinese.BuildQuitPrompt(core::StringId::KeyEscape, WIDTH, Narrow, lines);
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().text == "再按Esc退出游戏");
}

TEST_CASE("a notice still showing when the quit prompt covers it gets its full time once the prompt is gone") {
    constexpr u64 START = 50 * SECOND_NS;
    constexpr u64 PROMPT_END = START + (20 * SECOND_NS);
    app::Hud hud = English();
    REQUIRE(NoticeAt(hud, SAVED, START).size() == 1);
    std::vector<gfx::HudLine> prompt;
    hud.BuildQuitPrompt(core::StringId::KeyEscape, WIDTH, Narrow, prompt); // drawn instead of the notice, far past its life
    const std::vector<gfx::HudLine> after = NoticeAt(hud, SAVED, PROMPT_END);
    CHECK(after.size() == 1);
    CHECK(NoticeAt(hud, SAVED, PROMPT_END + (39 * SECOND_NS / 10)).size() == 1);
    CHECK(NoticeAt(hud, SAVED, PROMPT_END + (41 * SECOND_NS / 10)).empty());
}

TEST_CASE("a notice that had already gone, or never showed, is not brought back by the prompt") {
    constexpr u64 START = 50 * SECOND_NS;
    app::Hud hud = English();
    REQUIRE(NoticeAt(hud, SAVED, START).size() == 1);
    REQUIRE(NoticeAt(hud, SAVED, START + (5 * SECOND_NS)).empty());
    std::vector<gfx::HudLine> prompt;
    hud.BuildQuitPrompt(core::StringId::KeyEscape, WIDTH, Narrow, prompt);
    CHECK(NoticeAt(hud, SAVED, START + (6 * SECOND_NS)).empty());
}

TEST_CASE("a notice is centred on the target, whatever its width") {
    constexpr f32 TEXT_WIDTH = 200.0F;
    app::Hud hud = English();
    std::vector<gfx::HudLine> lines;
    hud.BuildNotice(SAVED, 0, WIDTH, [](std::string_view /*text*/) { return TEXT_WIDTH; }, lines);
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().topLeft.x == (static_cast<f32>(WIDTH) - TEXT_WIDTH) / 2.0F);
    CHECK_FALSE(lines.front().alignRight);
}

TEST_CASE("a notice runs on the wall time it is given alone, never on the game's clock") {
    // BuildNotice takes no render tick, which is what a pause holds: the notice fades on its wall time whatever the
    // world does, and the app hands it the wall clock every drawn frame.
    app::Hud hud = English();
    static_cast<void>(NoticeAt(hud, SAVED, 0));
    for (const u64 nowNs : { SECOND_NS, 2 * SECOND_NS, 3 * SECOND_NS }) {
        CHECK(NoticeAt(hud, SAVED, nowNs).size() == 1);
    }
    CHECK(NoticeAt(hud, SAVED, 5 * SECOND_NS).empty());
}

// A width of 12 pixels a character, by characters rather than bytes.
f32 PerCharacter(std::string_view text) {
    constexpr f32 CHARACTER = 12.0F;
    constexpr u8 CONTINUATION_MASK = 0xC0;
    constexpr u8 CONTINUATION = 0x80;
    const auto characters =
        std::ranges::count_if(text, [](char byte) { return (static_cast<u8>(byte) & CONTINUATION_MASK) != CONTINUATION; });
    return CHARACTER * static_cast<f32>(characters);
}

constexpr u32 NARROW_WINDOW = 400;
constexpr u32 TINY_WINDOW = 200;

// Every row of `lines` fits the window less the insets, and the rows say `whole` read in order.
void CheckWrapped(const std::vector<gfx::HudLine>& lines, u32 window, std::string_view whole, bool joinedBySpaces) {
    std::string said;
    for (const gfx::HudLine& line : lines) {
        CHECK(PerCharacter(line.text) <= static_cast<f32>(window) - (2.0F * HUD.dateInset));
        CHECK(line.topLeft.x >= 0.0F);
        CHECK(line.topLeft.x + PerCharacter(line.text) <= static_cast<f32>(window));
        if (!said.empty() && joinedBySpaces) {
            said += ' ';
        }
        said += line.text;
    }
    CHECK(said == whole);
}

TEST_CASE("on a narrow window a notice wraps at spaces, below the date line, and keeps every word") {
    app::Hud hud = English();
    std::vector<gfx::HudLine> lines;
    hud.BuildDate(MARCH_TWELFTH, RUNNING, NARROW_WINDOW, PerCharacter, lines);
    REQUIRE(hud.DateLineArea().has_value());
    const core::Rect date = hud.DateLineArea().value_or(core::Rect{});
    std::vector<gfx::HudLine> notice;
    hud.BuildNotice(
        { .serial = 1, .kind = core::NoticeKind::LoadRefused, .loadFailure = core::LoadFailure::OtherVersion },
        0,
        NARROW_WINDOW,
        PerCharacter,
        notice
    );
    REQUIRE(notice.size() > 1);
    for (const gfx::HudLine& line : notice) {
        CHECK(line.topLeft.y >= date.max.y);
    }
    CHECK(notice.at(1).topLeft.y == notice.at(0).topLeft.y + HUD.lineHeight);
    CheckWrapped(notice, NARROW_WINDOW, "Couldn't load: the save is from another version of the game", true);
}

TEST_CASE("new effects re-lay a notice that is showing, with their insets and line height") {
    constexpr f32 TALLER_LINES = 2.0F;
    constexpr f32 WIDER_INSETS = 6.0F;
    app::Hud hud = English();
    const core::Notice refused{ .serial = 1,
                                .kind = core::NoticeKind::LoadRefused,
                                .loadFailure = core::LoadFailure::OtherVersion };
    std::vector<gfx::HudLine> before;
    hud.BuildNotice(refused, 0, NARROW_WINDOW, PerCharacter, before);
    REQUIRE(before.size() > 1);
    core::Effects tuned;
    tuned.hud.lineHeight = HUD.lineHeight * TALLER_LINES;
    tuned.hud.dateInset = HUD.dateInset * WIDER_INSETS;
    hud.SetEffects(tuned);
    std::vector<gfx::HudLine> after;
    hud.BuildNotice(refused, SECOND_NS, NARROW_WINDOW, PerCharacter, after);
    REQUIRE(after.size() >= 2);
    CHECK(after.at(0).topLeft.y == tuned.hud.dateInset + tuned.hud.lineHeight);
    CHECK(after.at(1).topLeft.y == after.at(0).topLeft.y + tuned.hud.lineHeight);
    for (const gfx::HudLine& line : after) {
        CHECK(
            PerCharacter(line.text) <= static_cast<f32>(NARROW_WINDOW) - (2.0F * tuned.hud.dateInset)
        ); // the new, wider insets
    }
}

TEST_CASE("a Chinese notice, with no spaces, wraps between characters and keeps them all") {
    app::Hud chinese(HudStrings(), { .language = core::Language::Chinese }, core::UiColours{});
    std::vector<gfx::HudLine> notice;
    chinese.BuildNotice(
        { .serial = 1, .kind = core::NoticeKind::LoadRefused, .loadFailure = core::LoadFailure::OtherVersion },
        0,
        TINY_WINDOW,
        PerCharacter,
        notice
    );
    REQUIRE(notice.size() > 1);
    CheckWrapped(notice, TINY_WINDOW, "无法读取：存档来自另一版本的游戏", false);
}

TEST_CASE("a notice that fits is one row, and a word wider than the window stays whole") {
    app::Hud hud = English();
    CHECK(NoticeAt(hud, SAVED, 0).size() == 1); // Narrow: nothing is wide
    std::vector<gfx::HudLine> lines;
    hud.BuildNotice({ .serial = 2, .kind = core::NoticeKind::Saved }, 0, 40, PerCharacter, lines);
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().text == "Saved"); // 60 px in a 40 px window: no break to make
}

TEST_CASE("a failure's notice is drawn in the warning colour with its reason filled in") {
    constexpr u32 FIRST = 0xFF00'0001U;
    const core::UiColours colours = HudColours(FIRST);
    app::Hud hud = English(colours);
    const std::vector<gfx::HudLine> save =
        NoticeAt(hud, { .serial = 1, .kind = core::NoticeKind::SaveFailed, .saveFailure = core::SaveFailure::DiskFull }, 0);
    REQUIRE(save.size() == 1);
    CHECK(save.front().text == "Couldn't save: the disk is full");
    CHECK(save.front().colour == colours.Of(core::UiColour::HudWarning));
    const std::vector<gfx::HudLine> load = NoticeAt(
        hud, { .serial = 2, .kind = core::NoticeKind::LoadRefused, .loadFailure = core::LoadFailure::NoSave }, SECOND_NS
    );
    REQUIRE(load.size() == 1);
    CHECK(load.front().text == "Couldn't load: there is no save");
    CHECK(load.front().colour == colours.Of(core::UiColour::HudWarning));
    const std::vector<gfx::HudLine> saved = NoticeAt(hud, { .serial = 3, .kind = core::NoticeKind::Saved }, 2 * SECOND_NS);
    REQUIRE(saved.size() == 1);
    CHECK(saved.front().colour == colours.Of(core::UiColour::HudText));
}

TEST_CASE("a notice reads in the HUD's language") {
    app::Hud chinese(HudStrings(), { .language = core::Language::Chinese }, core::UiColours{});
    const std::vector<gfx::HudLine> lines = NoticeAt(
        chinese, { .serial = 1, .kind = core::NoticeKind::LoadRefused, .loadFailure = core::LoadFailure::OtherVersion }, 0
    );
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().text == "无法读取：存档来自另一版本的游戏");
}

TEST_CASE("the same notice again starts nothing, and a new serial restarts the time") {
    constexpr u64 LATER = 10 * SECOND_NS;
    app::Hud hud = English();
    static_cast<void>(NoticeAt(hud, SAVED, 0));
    CHECK(NoticeAt(hud, SAVED, LATER).empty());
    CHECK(NoticeAt(hud, { .serial = 2, .kind = core::NoticeKind::Saved }, LATER).size() == 1);
    CHECK(NoticeAt(hud, { .serial = 2, .kind = core::NoticeKind::Saved }, LATER + (3 * SECOND_NS)).size() == 1);
    CHECK(NoticeAt(hud, { .serial = 2, .kind = core::NoticeKind::Saved }, LATER + (5 * SECOND_NS)).empty());
}

TEST_CASE("no notice yet draws nothing") {
    app::Hud hud = English();
    CHECK(NoticeAt(hud, {}, 0).empty());
}

TEST_CASE("a notice stays as long as the layout says") {
    constexpr f64 LONG_NOTICE = 10.0;
    app::Hud hud = English();
    core::Effects tuned;
    tuned.hud.noticeSeconds = LONG_NOTICE;
    hud.SetEffects(tuned);
    static_cast<void>(NoticeAt(hud, SAVED, 0));
    CHECK(NoticeAt(hud, SAVED, 9 * SECOND_NS).size() == 1);
    CHECK(NoticeAt(hud, SAVED, 11 * SECOND_NS).empty());
}

// The date line's or the pause mark's box and points around its edges.
constexpr core::Rect AREA{ .min = { .x = 1000.0F, .y = 16.0F }, .max = { .x = 1264.0F, .y = 40.0F } };
constexpr core::Vec2 MIDDLE{ .x = 1100.0F, .y = 20.0F };
constexpr core::Vec2 LAST_PIXEL{ .x = 1263.0F, .y = 39.0F };
constexpr core::Vec2 LEFT_OF{ .x = 999.0F, .y = 20.0F };
constexpr core::Vec2 ABOVE{ .x = 1100.0F, .y = 15.0F };
constexpr core::Vec2 RIGHT_EDGE{ .x = 1264.0F, .y = 20.0F };
constexpr core::Vec2 BOTTOM_EDGE{ .x = 1100.0F, .y = 40.0F };

TEST_CASE("a click on the pause mark resumes and does nothing else") {
    const std::optional<core::Action> inside = app::PauseClick(app::Control::Primary, platform::Device::Mouse, MIDDLE, AREA);
    REQUIRE(inside.has_value());
    CHECK(inside.value_or(core::Action{}).kind == core::ActionKind::TogglePause);
    CHECK(app::PauseClick(app::Control::Primary, platform::Device::Mouse, AREA.min, AREA).has_value());
    CHECK(app::PauseClick(app::Control::Primary, platform::Device::Mouse, LAST_PIXEL, AREA).has_value());
}

TEST_CASE("a click outside it passes to the world") {
    CHECK_FALSE(app::PauseClick(app::Control::Primary, platform::Device::Mouse, LEFT_OF, AREA).has_value());
    CHECK_FALSE(app::PauseClick(app::Control::Primary, platform::Device::Mouse, ABOVE, AREA).has_value());
    CHECK_FALSE(app::PauseClick(app::Control::Primary, platform::Device::Mouse, RIGHT_EDGE, AREA).has_value());
    CHECK_FALSE(app::PauseClick(app::Control::Primary, platform::Device::Mouse, BOTTOM_EDGE, AREA).has_value());
    // Another button over it, or no line showing, is the world's.
    CHECK_FALSE(app::PauseClick(app::Control::Secondary, platform::Device::Mouse, MIDDLE, AREA).has_value());
    CHECK_FALSE(app::PauseClick(app::Control::Primary, platform::Device::Mouse, MIDDLE, std::nullopt).has_value());
    // A press from the keyboard or a gamepad has no pointer: it is the world's, wherever its position says.
    CHECK_FALSE(app::PauseClick(app::Control::Primary, platform::Device::Keyboard, MIDDLE, AREA).has_value());
    CHECK_FALSE(app::PauseClick(app::Control::Primary, platform::Device::Gamepad, MIDDLE, AREA).has_value());
}

} // namespace
