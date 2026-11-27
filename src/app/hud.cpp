#include "app/hud.hpp"

#include "core/abilities.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/profile.hpp"
#include "core/tick_clock.hpp"

namespace app {

namespace {

// Between a slot line's control, its ability and its seconds left.
constexpr std::string_view SEPARATOR = "  ";
// The specials' and the ultimate's keys, from Slot::Special1 on: their digits read the same in every language.
constexpr std::array<std::string_view, 5> DIGIT_KEYS{ { "1", "2", "3", "4", "5" } };

/// The string naming the control that casts `slot`, if a string names it: the specials' and the ultimate's are digits.
std::optional<core::StringId> KeyOf(core::Slot slot) {
    if (slot == core::Slot::Generator) {
        return core::StringId::KeyLeftClick;
    }
    if (slot == core::Slot::Spender) {
        return core::StringId::KeyRightClick;
    }
    if (slot == core::Slot::Movement) {
        return core::StringId::KeySpace;
    }
    return std::nullopt;
}

/// The string naming `ability`, or the empty slot's for None.
core::StringId NameOf(core::AbilityKind ability) {
    if (ability == core::AbilityKind::FireBolt) {
        return core::StringId::FireBolt;
    }
    if (ability == core::AbilityKind::PoisonLance) {
        return core::StringId::PoisonLance;
    }
    if (ability == core::AbilityKind::Dash) {
        return core::StringId::Dash;
    }
    if (ability == core::AbilityKind::FlyingSwords) {
        return core::StringId::FlyingSwords;
    }
    return core::StringId::SlotEmpty;
}

/// `value` over `most`, within 0 to 1; 0 with no most.
f32 FractionOf(i64 value, i64 most) {
    if (most <= 0) {
        return 0.0F;
    }
    return static_cast<f32>(std::clamp(static_cast<f64>(value) / static_cast<f64>(most), 0.0, 1.0));
}

/// The string telling why a save wasn't written, in SaveFailure's order.
constexpr std::array<core::StringId, 4> SAVE_REASONS{ { core::StringId::ReasonNoFolder,
                                                        core::StringId::ReasonDiskFull,
                                                        core::StringId::ReasonNotAllowed,
                                                        core::StringId::ReasonSaveOther } };

static_assert(SAVE_REASONS.size() == core::SAVE_FAILURES, "a reason string for each way a save fails");

/// The string telling why a load was refused, in LoadFailure's order.
constexpr std::array<core::StringId, 6> LOAD_REASONS{ { core::StringId::ReasonNoFolder,
                                                        core::StringId::ReasonNoSave,
                                                        core::StringId::ReasonDamaged,
                                                        core::StringId::ReasonOtherVersion,
                                                        core::StringId::ReasonOtherWorld,
                                                        core::StringId::ReasonMalformed } };

static_assert(LOAD_REASONS.size() == core::LOAD_FAILURES, "a reason string for each way a load is refused");

/// Whether a line of `text` may break at `pos` (0 < pos < size): after a space, and at every edge of a non-ASCII character,
/// since Chinese is written without spaces.
bool MayBreakAt(std::string_view text, std::size_t pos) {
    const auto byte = [&text](std::size_t index) { return static_cast<u8>(text[index]); };
    constexpr u8 ASCII_END = 0x80;
    constexpr u8 CONTINUATION_MASK = 0xC0;
    constexpr u8 CONTINUATION = 0x80;
    if (text[pos - 1] == ' ') {
        return true;
    }
    const bool startsCharacter = (byte(pos) & CONTINUATION_MASK) != CONTINUATION;
    return startsCharacter && (byte(pos) >= ASCII_END || byte(pos - 1) >= ASCII_END);
}

constexpr f64 NS_PER_SECOND = 1e9;
constexpr f32 HALF = 0.5F;
constexpr f32 BOTH_SIDES = 2.0F;

} // namespace

std::optional<core::Action> DateLineClick(
    Control control,
    platform::Device device,
    core::Vec2 position,
    const std::optional<core::Rect>& area
) {
    if (control != Control::Primary || device != platform::Device::Mouse || !area) {
        return std::nullopt;
    }
    const bool inside =
        position.x >= area->min.x && position.x < area->max.x && position.y >= area->min.y && position.y < area->max.y;
    if (!inside) {
        return std::nullopt;
    }
    return core::Action{ .kind = core::ActionKind::ToggleWorldPause };
}

Hud::Hud(std::shared_ptr<const core::Strings> strings, const gfx::TextOptions& text, const core::UiColours& colours)
  : m_strings{ std::move(strings) }
  , m_text{ text }
  , m_colours{ colours } {
}

void Hud::SetColours(const core::UiColours& colours) {
    m_colours = colours;
}

void Hud::SetEffects(const core::Effects& effects) {
    m_layout = effects.hud;
    m_noticeKey.reset(); // the notice's rows depend on the layout
}

void Hud::SetTextOptions(const gfx::TextOptions& text) {
    m_text = text;
    m_noticeKey.reset(); // the notice's rows depend on the text options
}

void Hud::Play(const core::Event& event, f64 renderTick) {
    if (event.kind == core::EventKind::NotEnoughQi) {
        m_warnedUntil = renderTick + (m_layout.notEnoughQiSeconds * static_cast<f64>(core::TICKS_PER_SECOND));
    }
}

void Hud::Clear() {
    m_warnedUntil.reset();
}

const std::string& Hud::Text(core::StringId string) const {
    return m_strings->Text(string, m_text.language);
}

void Hud::Build(
    const core::CasterView& caster,
    f64 renderTick,
    u32 height,
    std::vector<gfx::HudLine>& lines,
    std::vector<gfx::HudBar>& bars
) {
    PN_PROFILE_ZONE();
    const u32 text = m_colours.Of(core::UiColour::HudText);
    // Over the ground, light text needs its dark edge to read on the pale ground; without one the slots turn to the ink,
    // as opaque as the text was, as the labels do. The bars' words stay light, on their bars.
    const bool inked = !m_text.outline && !m_text.shadow;
    const u32 ink = core::ScaledColour(m_colours.Of(core::UiColour::TextInk), core::OpacityOf(text));
    const u32 slotText = inked ? ink : text;
    const core::HudLayout& layout = m_layout;
    const u32 coolingText =
        inked ? core::ScaledColour(ink, layout.coolingInkOpacity) : m_colours.Of(core::UiColour::HudCooling);
    const f32 lineHeight = layout.lineHeight * m_text.scale;
    const core::Vec2 barSize{ .x = layout.barWidth * m_text.scale, .y = layout.barHeight * m_text.scale };
    const f32 firstSlot = static_cast<f32>(height) - layout.margin - (lineHeight * static_cast<f32>(core::SLOTS));
    const f32 qiTop = firstSlot - ((layout.barGap * m_text.scale) + barSize.y);
    const f32 healthTop = qiTop - ((layout.barGap * m_text.scale) + barSize.y);

    const bool warned = m_warnedUntil && renderTick < *m_warnedUntil;
    std::string& healthText = m_texts.at(0);
    std::string& qiText = m_texts.at(1);
    core::FillValue(healthText, Text(core::StringId::Health), caster.health, caster.healthMax);
    if (warned) {
        qiText = Text(core::StringId::NotEnoughQi);
    }
    else {
        core::FillValue(qiText, Text(core::StringId::Qi), caster.qi, caster.qiMax);
    }
    const auto barText = [&](const std::string& says, f32 top, u32 colour) {
        lines.push_back(
            { .text = says,
              .topLeft = { .x = layout.margin + (layout.barTextInset * m_text.scale),
                           .y = top - (layout.barTextRise * m_text.scale) },
              .colour = colour }
        );
    };
    barText(healthText, healthTop, text);
    barText(qiText, qiTop, warned ? m_colours.Of(core::UiColour::HudWarning) : text);

    for (std::size_t index = 0; index < core::SLOTS; ++index) {
        const auto slot = static_cast<core::Slot>(index);
        std::string& line = m_texts.at(2 + index);
        const std::optional<core::StringId> key = KeyOf(slot);
        line = key ? std::string_view{ Text(*key) } : DIGIT_KEYS.at(index - std::to_underlying(core::Slot::Special1));
        line += SEPARATOR;
        line += Text(NameOf(caster.loadout.at(index)));
        const f64 left = static_cast<f64>(caster.readyTick.at(index)) - renderTick;
        const bool cooling = left > 0.0;
        if (cooling) {
            const auto seconds = static_cast<i64>(std::ceil(left / static_cast<f64>(core::TICKS_PER_SECOND)));
            core::FillValue(m_seconds, Text(core::StringId::Cooldown), seconds, 0);
            line += SEPARATOR;
            line += m_seconds;
        }
        lines.push_back(
            { .text = line,
              .topLeft = { .x = layout.margin, .y = firstSlot + (lineHeight * static_cast<f32>(index)) },
              .colour = cooling ? coolingText : slotText }
        );
    }

    const u32 background = m_colours.Of(core::UiColour::BarBackground);
    bars.push_back(
        { .topLeft = { .x = layout.margin, .y = healthTop },
          .size = barSize,
          .fraction = FractionOf(caster.health, caster.healthMax),
          .fill = m_colours.Of(core::UiColour::HealthBar),
          .background = background }
    );
    bars.push_back(
        { .topLeft = { .x = layout.margin, .y = qiTop },
          .size = barSize,
          .fraction = FractionOf(caster.qi, caster.qiMax),
          .fill = m_colours.Of(core::UiColour::QiBar),
          .background = background }
    );
}

std::optional<core::Rect> Hud::DateLineArea() const {
    return m_dateArea;
}

void Hud::BuildDate(
    const std::optional<core::CalendarView>& calendar,
    u32 width,
    const TextWidth& textWidth,
    std::vector<gfx::HudLine>& lines
) {
    PN_PROFILE_ZONE();
    if (!calendar) {
        m_dateArea.reset();
        return;
    }
    core::FillDate(m_date, Text(core::StringId::DateLine), calendar->month + 1, calendar->day + 1);
    if (calendar->paused) {
        m_date += SEPARATOR;
        m_date += Text(core::StringId::DatePaused);
    }
    const f32 right = static_cast<f32>(width) - m_layout.dateInset;
    const core::Vec2 size{ .x = std::max(m_layout.dateWidth * m_text.scale, textWidth(m_date)),
                           .y = m_layout.lineHeight * m_text.scale };
    m_dateArea = core::Rect{ .min = { .x = right - size.x, .y = m_layout.dateInset },
                             .max = { .x = right, .y = m_layout.dateInset + size.y } };
    // Over the ground, as the slots' lines are: the ink when the text has neither outline nor shadow.
    const u32 text = m_colours.Of(core::UiColour::HudText);
    const bool inked = !m_text.outline && !m_text.shadow;
    lines.push_back(
        { .text = m_date,
          .topLeft = { .x = right, .y = m_layout.dateInset },
          .colour = inked ? core::ScaledColour(m_colours.Of(core::UiColour::TextInk), core::OpacityOf(text)) : text,
          .alignRight = true }
    );
}

void Hud::BuildNotice(
    const core::Notice& notice,
    u64 nowNs,
    u32 width,
    const TextWidth& textWidth,
    std::vector<gfx::HudLine>& lines
) {
    PN_PROFILE_ZONE();
    if (notice.serial != m_noticeSerial) {
        m_noticeSerial = notice.serial;
        m_noticeStartNs = nowNs;
    }
    const bool shown = notice.kind != core::NoticeKind::None &&
                       static_cast<f64>(nowNs - std::min(nowNs, m_noticeStartNs)) < m_layout.noticeSeconds * NS_PER_SECOND;
    if (!shown) {
        return;
    }
    const bool failure = notice.kind == core::NoticeKind::SaveFailed || notice.kind == core::NoticeKind::LoadRefused;
    // Over the ground, as the date line is: the ink when the text has neither outline nor shadow. A failure's colour is
    // extra: its words carry the meaning.
    const u32 text = m_colours.Of(core::UiColour::HudText);
    const bool inked = !m_text.outline && !m_text.shadow;
    const u32 plain = inked ? core::ScaledColour(m_colours.Of(core::UiColour::TextInk), core::OpacityOf(text)) : text;
    const NoticeKey key{
        .serial = notice.serial, .width = width, .scaleBits = std::bit_cast<u32>(m_text.scale), .language = m_text.language
    };
    if (m_noticeKey != key) {
        if (notice.kind == core::NoticeKind::SaveFailed) {
            const core::StringId reason = SAVE_REASONS.at(std::to_underlying(notice.saveFailure));
            core::FillReason(m_noticeText, Text(core::StringId::NoticeSaveFailed), Text(reason));
        }
        else if (notice.kind == core::NoticeKind::LoadRefused) {
            const core::StringId reason = LOAD_REASONS.at(std::to_underlying(notice.loadFailure));
            core::FillReason(m_noticeText, Text(core::StringId::NoticeLoadFailed), Text(reason));
        }
        else {
            m_noticeText = Text(
                notice.kind == core::NoticeKind::LoadedBackup ? core::StringId::NoticeLoadedBackup : core::StringId::NoticeSaved
            );
        }
        LayNotice(static_cast<f32>(width), textWidth);
        m_noticeKey = key;
    }
    // On the row below the date line's, so the two never meet.
    const f32 rowHeight = m_layout.lineHeight * m_text.scale;
    f32 top = m_layout.dateInset + rowHeight;
    for (const NoticeRow& row : m_noticeRows) {
        lines.push_back(
            { .text = std::string_view{ m_noticeText }.substr(row.begin, row.length),
              .topLeft = { .x = row.left, .y = top },
              .colour = failure ? m_colours.Of(core::UiColour::HudWarning) : plain }
        );
        top += rowHeight;
    }
}

void Hud::LayNotice(f32 width, const TextWidth& textWidth) {
    m_noticeRows.clear();
    const std::string_view all = m_noticeText;
    const f32 room = std::max(width - (BOTH_SIDES * m_layout.dateInset), 1.0F);
    const auto trimmed = [&all](std::size_t start, std::size_t end) {
        while (end > start && all[end - 1] == ' ') {
            --end;
        }
        return all.substr(start, end - start);
    };
    std::size_t start = 0;
    while (start < all.size()) {
        std::size_t end = all.size();
        if (textWidth(all.substr(start)) > room) {
            // The furthest break that still fits; the first one when none does, as a word can't be cut.
            std::size_t first = end;
            std::size_t fits = end;
            for (std::size_t pos = start + 1; pos < all.size(); ++pos) {
                if (!MayBreakAt(all, pos)) {
                    continue;
                }
                first = std::min(first, pos);
                if (textWidth(trimmed(start, pos)) > room) {
                    break;
                }
                fits = pos;
            }
            end = fits < all.size() ? fits : first;
        }
        const std::string_view row = trimmed(start, end);
        m_noticeRows.push_back({ .begin = start, .length = row.size(), .left = (width - textWidth(row)) * HALF });
        start = end;
    }
}

} // namespace app
