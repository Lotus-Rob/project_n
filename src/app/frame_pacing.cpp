#include "app/frame_pacing.hpp"

#include "core/cxx23.hpp" // IWYU pragma: keep

namespace app {

namespace {

u64 PeriodOf(const PacingInputs& inputs, const Caps& caps) {
    return inputs.focused ? caps.pausedNs : caps.unfocusedNs;
}

bool Changed(const PacingInputs& inputs, const Caps& caps) {
    return inputs.inputArrived || inputs.cameraMoving || inputs.newSnapshot || inputs.fading || inputs.redraw ||
           inputs.loading || caps.redrawHeld;
}

// A clock read before the last draw's stamp counts as no time passed.
u64 SinceDraw(const PacingInputs& inputs) {
    return inputs.nowNs - std::min(inputs.nowNs, inputs.lastDrawNs);
}

std::expected<std::optional<u64>, core::Error> CapNsOf(std::span<const char* const> args, std::string_view name) {
    const auto flag = std::ranges::find(args, name);
    if (flag == args.end()) {
        return std::nullopt;
    }
    const std::string_view text = std::next(flag) == args.end() ? std::string_view{} : std::string_view{ *std::next(flag) };
    u64 hertz = 0;
    const char* last = std::to_address(text.end());
    const auto [end, error] = std::from_chars(std::to_address(text.begin()), last, hertz);
    if (error != std::errc{} || end != last || hertz < 1 || hertz > MOST_CAP_HZ) {
        return std::unexpected{ core::Error{
            std::format("{}: '{}' isn't a whole number of frames a second from 1 to {}", name, text, MOST_CAP_HZ) } };
    }
    return core::NS_PER_SECOND / hertz;
}

} // namespace

bool DrawDue(const PacingInputs& inputs, const Caps& caps) {
    if (!inputs.visible) {
        return false;
    }
    if (!inputs.paused) {
        return true;
    }
    return SinceDraw(inputs) >= PeriodOf(inputs, caps) && Changed(inputs, caps);
}

u64 WaitFor(const PacingInputs& inputs, const Caps& caps) {
    if (!inputs.visible) {
        return inputs.paused ? std::min(HIDDEN_WAIT_NS, PeriodOf(inputs, caps)) : HIDDEN_WAIT_NS;
    }
    if (!inputs.paused) {
        return 0;
    }
    const u64 periodNs = PeriodOf(inputs, caps);
    if (!Changed(inputs, caps)) {
        return periodNs;
    }
    return periodNs - std::min(periodNs, SinceDraw(inputs));
}

std::expected<Caps, core::Error> CapsOf(std::span<const char* const> args) {
    Caps caps{};
    const std::expected<std::optional<u64>, core::Error> paused = CapNsOf(args, "--paused-cap-hz");
    if (!paused) {
        return std::unexpected{ paused.error() };
    }
    const std::expected<std::optional<u64>, core::Error> unfocused = CapNsOf(args, "--unfocused-cap-hz");
    if (!unfocused) {
        return std::unexpected{ unfocused.error() };
    }
    caps.pausedNs = paused->value_or(caps.pausedNs);
    caps.unfocusedNs = unfocused->value_or(caps.unfocusedNs);
    caps.redrawHeld = caps.redrawHeld || std::ranges::contains(args, std::string_view{ "--paused-redraw" });
    return caps;
}

void DrawLatch::Drawn(const DrawnFrame& frame) {
    m_lastDrawNs = frame.nowNs;
    m_cameraMoved = frame.cameraMoved;
    m_promptShown = frame.promptShown;
    if (frame.presented) {
        m_input = false;
        m_redraw = false;
        m_shownSequence = frame.sequence;
    }
    else {
        // What it drew was never seen, and a fade or notice it ended reports done now: the cap retries it.
        m_redraw = true;
    }
}

void DrawLatch::Fill(PacingInputs& inputs, std::optional<u64> drawnSequence, bool cameraWantsToMove) const {
    inputs.inputArrived = m_input;
    inputs.redraw = m_redraw;
    inputs.cameraMoving = m_cameraMoved || cameraWantsToMove;
    inputs.newSnapshot = drawnSequence.has_value() && drawnSequence != m_shownSequence;
    inputs.lastDrawNs = m_lastDrawNs;
}

std::optional<u32> PausedDraws::Note(bool paused, bool drawn, u64 nowNs) {
    if (!paused) {
        m_startNs.reset();
        m_given.reset();
        return std::nullopt;
    }
    std::optional<u32> ended = std::nullopt;
    if (!m_startNs) {
        m_startNs = nowNs;
        m_count = 0;
    }
    else if (nowNs - std::min(nowNs, *m_startNs) >= core::NS_PER_SECOND) {
        ended = m_count;
        m_startNs = nowNs;
        m_count = 0;
    }
    if (drawn) {
        ++m_count;
    }
    if (!ended || ended == m_given) {
        return std::nullopt;
    }
    m_given = ended;
    return m_given;
}

} // namespace app
