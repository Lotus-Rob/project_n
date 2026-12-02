#pragma once

/// @file
/// @ingroup app
/// The temporary HUD: the player's health and Qi as bars with their numbers written on them,
/// and each slot's control, ability and cooldown, at the bottom left; on the world map the date line at the top right,
/// the HUD's one clickable area. Pure: it lays out lines and bars in target pixels,
/// which the renderer draws (gfx::HudDraw), and tests read them without a device.

#include "app/bindings.hpp"
#include "app/control_names.hpp"
#include "core/effects.hpp"
#include "core/frame.hpp"
#include "core/rect.hpp"
#include "core/strings.hpp"
#include "core/types.hpp"
#include "core/ui_colours.hpp"
#include "core/vec2.hpp"
#include "gfx/hud_draw.hpp"
#include "gfx/renderer.hpp"
#include "platform/window.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace app {

/// The action a press of `control` from `device` at window position `position` sends when it lands in the pause mark's or the
/// date line's `area`: the game's pause toggled, and nothing else (the press is the HUD's, never the world's). None for another
/// control, a device that isn't the mouse (only it has a position), a position outside the area (its top and left edges
/// in, its bottom and right out) or no area (neither showing).
[[nodiscard]] std::optional<core::Action> PauseClick(
    Control control,
    platform::Device device,
    core::Vec2 position,
    const std::optional<core::Rect>& area
);

/// How wide a HUD line saying its text is drawn, in target pixels at the text scale (gfx::Renderer::HudLineWidth()).
using TextWidth = std::function<f32(std::string_view)>;

/// Lays out the temporary HUD each frame from the player's casting state (core::CasterView). At the bottom left, top to
/// bottom: the health bar (core::UiColour::HealthBar on BarBackground) with "Health {value}/{max}" on it, the Qi bar (QiBar on
/// BarBackground) with "Qi {value}/{max}" on it, then a line per slot in core::Slot's order: its control, its ability's
/// name or "—", and while it cools down its seconds left, rounded up. Every value shows as a number as well as a length;
/// a slot cooling down is drawn in HudCooling and shows its seconds; for `notEnoughQiSeconds` after a NotEnoughQi event,
/// the Qi bar's text reads "Not enough Qi" in HudWarning. Every colour comes from the table, the text from the strings.
/// With the text's outline and shadow both off, the slots' lines, over the ground, take TextInk as the labels do, as opaque
/// as HudText is (a cooling one at the layout's `coolingInkOpacity` of that), so they read on the pale ground; the bars' words,
/// on their bars, keep theirs. On the world map BuildDate() adds the date line at the top right, and DateLineArea() is a
/// clickable area: a click in it pauses or resumes the game (PauseClick()). In any other scene BuildPauseMark() shows
/// "Paused" in its place while paused, and PauseMarkArea() takes the click. Every size, gap and time is
/// core::HudLayout's, the shipped one until SetEffects().
class Hud {
public:
    /// A HUD showing `strings` as `text` says, the renderer's text options: in its language, its sizes its scale times
    /// those at text scale 1 (the renderer draws the lines at that scale too), its slots' colours following its outline
    /// and shadow; in `colours`.
    Hud(std::shared_ptr<const core::Strings> strings, const gfx::TextOptions& text, const core::UiColours& colours);

    /// Draws in `colours` from the next Build() on.
    void SetColours(const core::UiColours& colours);

    /// Lays out as `effects`' HUD layout says from the next Build() on, with the warning playing as it was.
    void SetEffects(const core::Effects& effects);

    /// Lays out as `text` says from the next Build() on.
    void SetTextOptions(const gfx::TextOptions& text);

    /// Plays `event` at render tick `renderTick`: a NotEnoughQi makes the Qi bar read "Not enough Qi" for
    /// the layout's `notEnoughQiSeconds` from then. Any other event changes nothing.
    void Play(const core::Event& event, f64 renderTick);

    /// Names each slot's control as `controls` say from the next Build() on (SlotControls()). Until it is called the
    /// HUD holds the keyboard's and the mouse's names.
    void SetSlotControls(const SlotControlNames& controls);

    /// Forgets the warning playing, for a new timeline, where it never happened.
    void Clear();

    /// Appends to `lines` and `bars` the HUD for `caster` at render tick `renderTick` on a target `height` pixels tall:
    /// the health line, the Qi line, then a line per slot, and the health bar, then the Qi bar. A slot cools down while
    /// its ready tick is past `renderTick`. A bar's fraction is its value over its most, within 0 to 1, and 0 with no most.
    /// The lines' texts live in the HUD, valid until the next Build().
    void Build(
        const core::CasterView& caster,
        f64 renderTick,
        u32 height,
        std::vector<gfx::HudLine>& lines,
        std::vector<gfx::HudBar>& bars
    );

    /// Appends to `lines` the date line for `calendar` on a target `width` pixels wide, and keeps its area (DateLineArea()):
    /// the month and day counted from 1 as StringId::DateLine says, and while the game is `paused` StringId::Paused
    /// after it, in the slots' text colour. The line ends at the box's right edge, `dateInset` in from the top right; the
    /// box is `lineHeight` tall times the text scale, and as wide as `textWidth` says the line is, but never narrower than
    /// `dateWidth` times the text scale, so all the text a player sees takes the click. With no calendar (not the world
    /// map) it appends nothing and the area is none. The text lives in the HUD, valid until the next BuildDate().
    void BuildDate(
        const std::optional<core::CalendarView>& calendar,
        bool paused,
        u32 width,
        const TextWidth& textWidth,
        std::vector<gfx::HudLine>& lines
    );

    /// Appends to `lines` the notice of a save or a load for `notice`, drawn at `nowNs` (wall time, whatever the game's
    /// pause does) on a target `width` pixels wide: a `serial` not seen before starts it, and for the layout's
    /// `noticeSeconds` from then it is centred (by `textWidth`) on the row under the date line's, `dateInset` plus a
    /// `lineHeight` down, wrapped at spaces (between characters in Chinese) onto further rows to fit `width` less the
    /// insets, so no word is cut off and it never meets the date line; in HudWarning for a
    /// failure and HudText (the ink, as the date line's, with neither outline nor shadow) otherwise. A serial seen
    /// before starts nothing, except that a notice a quit prompt covered (BuildQuitPrompt) starts its time again once the
    /// prompt is gone; none yet (0) draws nothing. The text lives in the HUD, valid until the next BuildNotice().
    void BuildNotice(
        const core::Notice& notice,
        u64 nowNs,
        u32 width,
        const TextWidth& textWidth,
        std::vector<gfx::HudLine>& lines
    );

    /// Whether the notice the last BuildNotice() drew has run out of its `noticeSeconds` by wall time `nowNs`, so the next
    /// BuildNotice() drops it; false when it drew none, and while a quit prompt drawn since covers it, whose notice gets
    /// its full time again once the prompt is gone.
    [[nodiscard]] bool NoticeOver(u64 nowNs) const;

    /// App calls exactly one of BuildQuitPrompt() and BuildNotice() each HUD frame: the prompt marks the notice it
    /// covers as held and the next BuildNotice() restarts that notice's clock, so a frame calling neither would leave the
    /// hold set.
    ///
    /// Appends to `lines` the quit prompt, "Press `control` again to quit" (`control` named in the HUD's language), laid out
    /// on the notice's row exactly as BuildNotice() lays a notice out, in HudText (the ink, as the date line's, with
    /// neither outline nor shadow). Nothing is laid out again until `control`, `width`, the text options or the layout
    /// change. The prompt is drawn instead of the notice, which it holds: a notice showing when the prompt covers it gets
    /// its full time again from the next BuildNotice(). The text lives in the HUD, valid until the next BuildQuitPrompt().
    void BuildQuitPrompt(core::StringId control, u32 width, const TextWidth& textWidth, std::vector<gfx::HudLine>& lines);

    /// Appends to `lines` the pause mark, StringId::Paused, when `paused`, laid out and inked as the date line is and in
    /// its place (right-aligned, `dateInset` in from the top right), and keeps its area (PauseMarkArea()). App passes
    /// `paused` only in a scene without a calendar, where the date line's row is free. Not paused, it appends nothing and
    /// the area is none. The box is measured once for a `width`, text scale and language, so a paused frame measures nothing
    /// after. The text lives in the HUD, valid while the HUD lives.
    void BuildPauseMark(bool paused, u32 width, const TextWidth& textWidth, std::vector<gfx::HudLine>& lines);

    /// The pause mark's box from the last BuildPauseMark(), in target pixels: what a click resumes by (PauseClick()).
    /// None while no mark shows.
    [[nodiscard]] std::optional<core::Rect> PauseMarkArea() const;

    /// What a click pauses or resumes by (PauseClick()): the pause mark's box (PauseMarkArea()) while it shows, else the
    /// date line's (DateLineArea()), else none.
    [[nodiscard]] std::optional<core::Rect> PauseArea() const;

    /// The date line's box from the last BuildDate(), in target pixels: what a click pauses by (PauseClick()). None
    /// while no date line shows.
    [[nodiscard]] std::optional<core::Rect> DateLineArea() const;

private:
    // The box of the date line's or the pause mark's `text` at the top right, as `textWidth` measures it.
    [[nodiscard]] core::Rect TopRightArea(const std::string& text, u32 width, const TextWidth& textWidth) const;
    // Appends `text` right-aligned at `area`'s top right, inked as PlainColour() says.
    void AppendTopRight(const std::string& text, const core::Rect& area, std::vector<gfx::HudLine>& lines) const;

    // The text of `string` in the HUD's language.
    [[nodiscard]] const std::string& Text(core::StringId string) const;

    std::shared_ptr<const core::Strings> m_strings;
    gfx::TextOptions m_text;
    core::UiColours m_colours;
    core::HudLayout m_layout{};                      // the shipped layout until SetEffects()
    SlotControlNames m_slotControls;                 // each slot's control, by core::Slot
    std::optional<f64> m_warnedUntil = std::nullopt; // the render tick the warning ends at
    // Each line's text, the bars' first: kept from frame to frame, so a frame allocates nothing once they have grown.
    std::array<std::string, 2 + core::SLOTS> m_texts{};
    std::optional<core::Rect> m_dateArea = std::nullopt;
    std::optional<core::Rect> m_markArea = std::nullopt;
    // What the pause mark's box was measured for: it changes only with these.
    struct MarkKey {
        u32 width = 0;
        u32 scaleBits = 0;
        core::Language language = core::Language::English;
        [[nodiscard]] bool operator==(const MarkKey&) const = default;
    };
    std::optional<MarkKey> m_markKey = std::nullopt;
    core::Rect m_markBox{};
    std::string m_date; // the date line's text, kept likewise
    std::string m_seconds;
    // One row of the notice's text: its bytes of its NoticeLayout's text and where it starts, centred.
    struct NoticeRow {
        std::size_t begin;
        std::size_t length;
        f32 left;
    };
    // What the rows were laid out for: they change only with these, so a frame measures nothing once they are laid.
    struct NoticeKey {
        u64 serial = 0;
        u32 width = 0;
        u32 scaleBits = 0; // the text scale's bits: compared exactly, as a change is what matters
        core::Language language = core::Language::English;
        [[nodiscard]] bool operator==(const NoticeKey&) const = default;
    };
    // A line of text on the notice's row: its text, and the rows it is laid out in.
    struct NoticeLayout {
        std::string text;
        std::vector<NoticeRow> rows;
    };
    // Lays `layout`'s text out in rows no wider than the target's `width` less the insets, breaking at spaces (and between
    // Chinese characters), so no word of a reason is cut off.
    void LayNotice(NoticeLayout& layout, f32 width, const TextWidth& textWidth) const;
    // Appends `layout`'s rows to `lines` from the row under the date line's, in `colour`.
    void AppendNoticeRows(const NoticeLayout& layout, u32 colour, std::vector<gfx::HudLine>& lines) const;
    // The ink for text over the ground: the date line's.
    [[nodiscard]] u32 PlainColour() const;

    NoticeLayout m_notice; // the notice's text and rows, kept likewise
    NoticeLayout m_prompt; // the quit prompt's
    // What the prompt was laid out for.
    struct PromptKey {
        core::StringId control = core::StringId::KeyEscape;
        u32 width = 0;
        u32 scaleBits = 0;
        core::Language language = core::Language::English;
        [[nodiscard]] bool operator==(const PromptKey&) const = default;
    };
    std::optional<PromptKey> m_promptKey = std::nullopt;
    bool m_noticeLive = false;  // whether the last BuildNotice() drew the notice
    bool m_promptDrawn = false; // whether a prompt was drawn since then, covering it
    std::optional<NoticeKey> m_noticeKey = std::nullopt;
    u64 m_noticeSerial = 0;  // the last notice's serial: a new one starts the notice
    u64 m_noticeStartNs = 0; // when that notice started, on the frame's clock
};

} // namespace app
