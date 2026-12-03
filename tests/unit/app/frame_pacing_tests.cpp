#include "app/frame_pacing.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/tick_clock.hpp"

#include <doctest/doctest.h>

namespace {

constexpr u64 MS = core::NS_PER_MS;
constexpr app::Caps CAPS{ .pausedNs = 16 * MS, .unfocusedNs = 100 * MS, .redrawHeld = false };
constexpr u64 LAST_DRAW_NS = 1'000 * MS;

// A focused, visible, paused game at rest, a full paused cap period after its last draw.
constexpr app::PacingInputs IDLE{ .paused = true,
                                  .focused = true,
                                  .visible = true,
                                  .inputArrived = false,
                                  .cameraMoving = false,
                                  .newSnapshot = false,
                                  .fading = false,
                                  .redraw = false,
                                  .loading = false,
                                  .nowNs = LAST_DRAW_NS + CAPS.pausedNs,
                                  .lastDrawNs = LAST_DRAW_NS };

TEST_CASE("a paused game at rest draws nothing") {
    CHECK_FALSE(app::DrawDue(IDLE, CAPS));
    app::PacingInputs longAfter = IDLE;
    longAfter.nowNs = LAST_DRAW_NS + (60 * core::NS_PER_SECOND);
    CHECK_FALSE(app::DrawDue(longAfter, CAPS));
}

TEST_CASE("a paused game draws for each thing that changes the picture") {
    // Each sample is IDLE with one reason set (a member pointer here trips MSVC's C4371 on the struct's layout).
    const auto with = [](void (*set)(app::PacingInputs&)) {
        app::PacingInputs in = IDLE;
        set(in);
        return in;
    };
    struct Case {
        const char* why;
        app::PacingInputs in;
    };
    const std::array cases{
        Case{ .why = "an input event", .in = with([](app::PacingInputs& in) { in.inputArrived = true; }) },
        Case{ .why = "a camera move", .in = with([](app::PacingInputs& in) { in.cameraMoving = true; }) },
        Case{ .why = "a new snapshot", .in = with([](app::PacingInputs& in) { in.newSnapshot = true; }) },
        Case{ .why = "a fade under way", .in = with([](app::PacingInputs& in) { in.fading = true; }) },
        Case{ .why = "a resize or an expose", .in = with([](app::PacingInputs& in) { in.redraw = true; }) },
        Case{ .why = "a scene loading", .in = with([](app::PacingInputs& in) { in.loading = true; }) },
    };
    for (const Case& sample : cases) {
        INFO(sample.why);
        const app::PacingInputs& in = sample.in;
        CHECK(app::DrawDue(in, CAPS));
    }
}

TEST_CASE("a paused game draws at most once a cap period") {
    app::PacingInputs moving = IDLE;
    moving.cameraMoving = true;
    struct Case {
        const char* why;
        bool focused;
        u64 sinceDrawNs;
        bool due;
    };
    const std::array cases{
        Case{ .why = "focused, just drawn", .focused = true, .sinceDrawNs = 0, .due = false },
        Case{ .why = "focused, a moment short of the cap", .focused = true, .sinceDrawNs = CAPS.pausedNs - 1, .due = false },
        Case{ .why = "focused, at the cap", .focused = true, .sinceDrawNs = CAPS.pausedNs, .due = true },
        Case{ .why = "unfocused, past the paused cap", .focused = false, .sinceDrawNs = CAPS.pausedNs, .due = false },
        Case{ .why = "unfocused, a moment short of its cap",
              .focused = false,
              .sinceDrawNs = CAPS.unfocusedNs - 1,
              .due = false },
        Case{ .why = "unfocused, at its cap", .focused = false, .sinceDrawNs = CAPS.unfocusedNs, .due = true },
    };
    for (const Case& sample : cases) {
        INFO(sample.why);
        app::PacingInputs in = moving;
        in.focused = sample.focused;
        in.nowNs = LAST_DRAW_NS + sample.sinceDrawNs;
        CHECK(app::DrawDue(in, CAPS) == sample.due);
    }
}

TEST_CASE("a running game draws every frame, focused or not, and nothing draws while hidden") {
    app::PacingInputs running = IDLE;
    running.paused = false;
    running.nowNs = LAST_DRAW_NS; // drawn this very moment, and nothing changed
    CHECK(app::DrawDue(running, CAPS));
    running.focused = false; // a replay plays on with the window unfocused
    CHECK(app::DrawDue(running, CAPS));
    running.visible = false;
    CHECK_FALSE(app::DrawDue(running, CAPS));
    app::PacingInputs hidden = IDLE;
    hidden.visible = false;
    hidden.inputArrived = true;
    CHECK_FALSE(app::DrawDue(hidden, CAPS));
}

TEST_CASE("a paused game redraws its held snapshot once a cap period when asked to") {
    constexpr app::Caps HELD{ .pausedNs = CAPS.pausedNs, .unfocusedNs = CAPS.unfocusedNs, .redrawHeld = true };
    CHECK(app::DrawDue(IDLE, HELD));
    app::PacingInputs early = IDLE;
    early.nowNs = LAST_DRAW_NS + (CAPS.pausedNs / 2);
    CHECK_FALSE(app::DrawDue(early, HELD));
    early.focused = false;
    early.nowNs = LAST_DRAW_NS + CAPS.unfocusedNs;
    CHECK(app::DrawDue(early, HELD));
}

TEST_CASE("the loop waits no longer than the cap") {
    struct Case {
        const char* why;
        app::PacingInputs in;
        u64 waitNs;
    };
    app::PacingInputs running = IDLE;
    running.paused = false;
    app::PacingInputs idleUnfocused = IDLE;
    idleUnfocused.focused = false;
    app::PacingInputs fadingSoon = IDLE;
    fadingSoon.fading = true;
    fadingSoon.nowNs = LAST_DRAW_NS + (4 * MS);
    app::PacingInputs fadingDue = IDLE;
    fadingDue.fading = true;
    app::PacingInputs hiddenRunning = running;
    hiddenRunning.visible = false;
    app::PacingInputs hiddenUnfocused = idleUnfocused;
    hiddenUnfocused.visible = false;
    app::PacingInputs clockBehind = IDLE; // a draw stamped after this reading of the clock
    clockBehind.inputArrived = true;
    clockBehind.nowNs = LAST_DRAW_NS - MS;
    const std::array cases{
        Case{ .why = "running and focused: no wait", .in = running, .waitNs = 0 },
        Case{ .why = "paused at rest: a paused cap, to see a new snapshot", .in = IDLE, .waitNs = CAPS.pausedNs },
        Case{ .why = "unfocused at rest: an unfocused cap", .in = idleUnfocused, .waitNs = CAPS.unfocusedNs },
        Case{ .why = "a fade under way: until the cap allows its next frame", .in = fadingSoon, .waitNs = 12 * MS },
        Case{ .why = "a fade whose next frame is due: no wait", .in = fadingDue, .waitNs = 0 },
        Case{ .why = "hidden and running: about a tick, as ever", .in = hiddenRunning, .waitNs = app::HIDDEN_WAIT_NS },
        Case{ .why = "hidden and paused: no longer than the cap",
              .in = hiddenUnfocused,
              .waitNs = std::min(app::HIDDEN_WAIT_NS, CAPS.unfocusedNs) },
        Case{ .why = "a clock read before the last draw", .in = clockBehind, .waitNs = CAPS.pausedNs },
    };
    for (const Case& sample : cases) {
        INFO(sample.why);
        const u64 waitNs = app::WaitFor(sample.in, CAPS);
        CHECK(waitNs == sample.waitNs);
        if (sample.in.paused) {
            CHECK(waitNs <= (sample.in.focused ? CAPS.pausedNs : CAPS.unfocusedNs));
        }
    }
}

TEST_CASE("the caps are 60 Hz paused, 10 Hz unfocused, and a held snapshot is redrawn only on macOS") {
    constexpr app::Caps DEFAULTS{};
    CHECK(DEFAULTS.pausedNs == core::NS_PER_SECOND / 60);
    CHECK(DEFAULTS.unfocusedNs == core::NS_PER_SECOND / 10);
#ifdef __APPLE__
    CHECK(DEFAULTS.redrawHeld);
#else
    CHECK_FALSE(DEFAULTS.redrawHeld);
#endif
}

TEST_CASE("the cap flags set the caps; without them the caps are the defaults") {
    constexpr std::array<const char*, 6> BOTH{ { "project_n", "--paused-cap-hz", "30", "--unfocused-cap-hz", "5", "--world" } };
    constexpr std::array<const char*, 3> REDRAW{ { "project_n", "--world", "--paused-redraw" } };
    constexpr std::array<const char*, 2> WITHOUT{ { "project_n", "--world" } };
    const std::expected<app::Caps, core::Error> both = app::CapsOf(BOTH);
    const std::expected<app::Caps, core::Error> redraw = app::CapsOf(REDRAW);
    const std::expected<app::Caps, core::Error> without = app::CapsOf(WITHOUT);
    REQUIRE(both);
    CHECK(both->pausedNs == core::NS_PER_SECOND / 30);
    CHECK(both->unfocusedNs == core::NS_PER_SECOND / 5);
    CHECK(both->redrawHeld == app::REDRAW_HELD);
    REQUIRE(redraw);
    CHECK(redraw->redrawHeld);
    CHECK(redraw->pausedNs == app::Caps{}.pausedNs);
    REQUIRE(without);
    CHECK(without->pausedNs == app::Caps{}.pausedNs);
    CHECK(without->unfocusedNs == app::Caps{}.unfocusedNs);
    CHECK(without->redrawHeld == app::REDRAW_HELD);
}

TEST_CASE("a cap flag without a rate from 1 to the most is refused, naming the flag") {
    constexpr std::array<const char*, 2> MISSING{ { "project_n", "--paused-cap-hz" } };
    constexpr std::array<const char*, 3> ZERO{ { "project_n", "--unfocused-cap-hz", "0" } };
    constexpr std::array<const char*, 3> FRACTION{ { "project_n", "--paused-cap-hz", "29.97" } };
    constexpr std::array<const char*, 3> TOO_HIGH{ { "project_n", "--paused-cap-hz", "1001" } };
    for (const std::span<const char* const> args : { std::span<const char* const>{ MISSING },
                                                     std::span<const char* const>{ ZERO },
                                                     std::span<const char* const>{ FRACTION },
                                                     std::span<const char* const>{ TOO_HIGH } }) {
        const std::expected<app::Caps, core::Error> caps = app::CapsOf(args);
        REQUIRE_FALSE(caps);
        CHECK(caps.error().message.starts_with(args[1]));
    }
    constexpr std::array<const char*, 3> MOST{ { "project_n", "--paused-cap-hz", "1000" } };
    CHECK(app::CapsOf(MOST));
}

TEST_CASE("the paused frames drawn are counted a second at a time, each count once until it changes") {
    constexpr u64 START = 5 * core::NS_PER_SECOND;
    app::PausedDraws counted;
    // A second's drag at 60 frames a second: each 1/60 s, a frame drawn.
    for (u64 frame = 0; frame < 60; ++frame) {
        CHECK_FALSE(counted.Note(true, true, START + (frame * core::NS_PER_SECOND / 60)).has_value());
    }
    // The second ends at the next pass, which counts into the next second.
    CHECK(counted.Note(true, false, START + core::NS_PER_SECOND) == 60U);
    // Then idle: the passes come once a cap period and draw nothing.
    for (u64 pass = 1; pass < 10; ++pass) {
        CHECK_FALSE(counted.Note(true, false, START + core::NS_PER_SECOND + (pass * 100 * MS)).has_value());
    }
    CHECK(counted.Note(true, false, START + (2 * core::NS_PER_SECOND)) == 0U);
    CHECK_FALSE(counted.Note(true, false, START + (3 * core::NS_PER_SECOND)).has_value()); // still none: not again
    // Running ends the count; a new pause starts it afresh.
    CHECK_FALSE(counted.Note(false, true, START + (4 * core::NS_PER_SECOND)).has_value());
    CHECK_FALSE(counted.Note(true, false, START + (5 * core::NS_PER_SECOND)).has_value());
    CHECK(counted.Note(true, false, START + (6 * core::NS_PER_SECOND)) == 0U);
}

TEST_CASE("a frame drawn without reaching the screen asks for a retry, with no reason of its own") {
    app::DrawLatch latch;
    latch.Drawn({ .nowNs = LAST_DRAW_NS, .sequence = 3, .presented = false });
    app::PacingInputs in = IDLE;
    latch.Fill(in, 3, false);
    CHECK(in.redraw);
    latch.Drawn({ .nowNs = LAST_DRAW_NS + CAPS.pausedNs, .sequence = 3, .presented = true });
    in = IDLE;
    latch.Fill(in, 3, false);
    CHECK_FALSE(in.redraw);
}

TEST_CASE("an input or a redraw stays wanted over passes that draw nothing and frames that never show, until one shows") {
    app::DrawLatch latch;
    latch.Input();
    latch.Redraw();
    app::PacingInputs in = IDLE;
    latch.Fill(in, std::nullopt, false);
    CHECK(in.inputArrived);
    CHECK(in.redraw);
    // A frame drawn without a swapchain texture (a restore's out-of-date swapchain) or with a failed acquire shows nothing.
    latch.Drawn({ .nowNs = LAST_DRAW_NS, .sequence = 7, .cameraMoved = false, .promptShown = false, .presented = false });
    in = IDLE;
    latch.Fill(in, 7, false);
    CHECK(in.inputArrived);
    CHECK(in.redraw);
    CHECK(in.newSnapshot);                // never shown
    CHECK(in.lastDrawNs == LAST_DRAW_NS); // the cap still spaces the next try
    latch.Drawn({ .nowNs = LAST_DRAW_NS + CAPS.pausedNs, .sequence = 7, .presented = true });
    in = IDLE;
    latch.Fill(in, 7, false);
    CHECK_FALSE(in.inputArrived);
    CHECK_FALSE(in.redraw);
    CHECK_FALSE(in.newSnapshot);
    CHECK(in.lastDrawNs == LAST_DRAW_NS + CAPS.pausedNs);
}

TEST_CASE("a snapshot adopted after the last frame shown is new") {
    app::DrawLatch latch;
    app::PacingInputs in = IDLE;
    latch.Fill(in, std::nullopt, false);
    CHECK_FALSE(in.newSnapshot); // nothing adopted yet
    latch.Fill(in, 1, false);
    CHECK(in.newSnapshot); // the first
    latch.Drawn({ .nowNs = LAST_DRAW_NS, .sequence = 1, .presented = true });
    latch.Fill(in, 1, false);
    CHECK_FALSE(in.newSnapshot);
    latch.Fill(in, 2, false);
    CHECK(in.newSnapshot);
}

TEST_CASE("a scene load that ends asks for a frame, however the pass it ended in went") {
    app::DrawLatch latch;
    latch.Loading(true);
    latch.Loading(true);
    app::PacingInputs in = IDLE;
    latch.Fill(in, std::nullopt, false);
    CHECK_FALSE(in.redraw); // the load itself is the reason while it runs
    latch.Loading(false);
    latch.Fill(in, std::nullopt, false);
    CHECK(in.redraw);
    latch.Drawn({ .nowNs = LAST_DRAW_NS, .presented = true });
    latch.Loading(false);
    latch.Fill(in, std::nullopt, false);
    CHECK_FALSE(in.redraw); // once
}

TEST_CASE("the camera counts as moving while it moved in the last frame or wants to, and rests only then") {
    app::DrawLatch latch;
    app::PacingInputs in = IDLE;
    latch.Fill(in, std::nullopt, true);
    CHECK(in.cameraMoving); // a held pan with no frame drawn yet
    latch.Drawn({ .nowNs = LAST_DRAW_NS, .cameraMoved = true, .presented = true });
    latch.Fill(in, std::nullopt, false);
    CHECK(in.cameraMoving);
    CHECK_FALSE(latch.CameraRests(false, false)); // a pass between two capped frames of a move
    latch.Drawn({ .nowNs = LAST_DRAW_NS + CAPS.pausedNs, .cameraMoved = false, .presented = true });
    latch.Fill(in, std::nullopt, false);
    CHECK_FALSE(in.cameraMoving);
    CHECK(latch.CameraRests(false, false));
    CHECK_FALSE(latch.CameraRests(true, false)); // a drawn pass moved its clock itself
    CHECK_FALSE(latch.CameraRests(false, true)); // a pan held, waiting for the cap
}

TEST_CASE("the quit prompt the last frame drew is remembered, shown or not") {
    app::DrawLatch latch;
    CHECK_FALSE(latch.PromptShown());
    latch.Drawn({ .nowNs = LAST_DRAW_NS, .promptShown = true, .presented = true });
    CHECK(latch.PromptShown());
    latch.Drawn({ .nowNs = LAST_DRAW_NS + CAPS.pausedNs, .promptShown = false, .presented = false });
    CHECK_FALSE(latch.PromptShown());
}

} // namespace
