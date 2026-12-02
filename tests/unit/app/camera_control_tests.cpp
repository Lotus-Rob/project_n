#include "app/bindings.hpp"
#include "app/camera_control.hpp"
#include "app/view.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/frame.hpp"
#include "game/scene.hpp"
#include "game/scenes.hpp"
#include "game/scenes/world.hpp"
#include "gfx/camera.hpp"

#include <doctest/doctest.h>

namespace {

using core::CameraKind;

// A window the reference size fits exactly: at zoom 1 a pixel is a world unit, and the shorter side is its height.
constexpr i32 WIDTH = 1'920;
constexpr i32 HEIGHT = 1'080;
constexpr f32 SECONDS = 0.05F; // one frame's time
constexpr f32 HALF_ZOOM = 0.5F;
constexpr f32 DOUBLE_ZOOM = 2.0F;
constexpr core::Vec2 WINDOW_CENTRE{ .x = WIDTH / 2.0F, .y = HEIGHT / 2.0F };
constexpr core::Vec2 PLAYER{ .x = 5'000.0F, .y = -3'000.0F };
constexpr core::Vec2 WALKED{ .x = 5'400.0F, .y = -2'800.0F }; // the player a few steps on
constexpr core::Vec2 RIGHT{ .x = 1.0F, .y = 0.0F };
constexpr core::Vec2 DOWN{ .x = 0.0F, .y = 1.0F };
constexpr core::Vec2 LEFT_EDGE{ .x = 0.0F, .y = 500.0F }; // on the window's left edge, in the edge band
constexpr f32 PAST = 5.0F;                                // pixels past the window's edge, as a captured mouse reports

// A frame of `kind`'s first scene change with nothing pressed and the cursor away from the edges.
app::CameraInput Frame(CameraKind kind) {
    return { .kind = kind, .cursor = WINDOW_CENTRE, .width = WIDTH, .height = HEIGHT, .seconds = SECONDS };
}

// The world distance a full-speed pan covers in one frame at `zoom` in the test window.
f32 PanStep(f32 zoom) {
    return app::PAN_SCREENS_PER_SECOND * (static_cast<f32>(HEIGHT) / zoom) * SECONDS;
}

// The edge band's width in the test window's pixels.
constexpr f32 BAND = app::EDGE_BAND * static_cast<f32>(HEIGHT);

void CheckPoint(core::Vec2 centre, core::Vec2 expected) {
    CHECK(centre.x == doctest::Approx(expected.x));
    CHECK(centre.y == doctest::Approx(expected.y));
}

void CheckAt(const app::CameraControl& control, core::Vec2 expected) {
    CheckPoint(control.Camera().centre, expected);
}

TEST_CASE("a scene that follows nothing starts its camera where its publishes cull before a view arrives") {
    std::size_t still = 0;
    for (const game::Scene* scene : game::Scenes()) {
        const game::SceneTraits& traits = scene->Traits();
        if (traits.camera != CameraKind::Pan) {
            continue; // these follow the player, round whom the host culls
        }
        ++still;
        CAPTURE(traits.name);
        app::CameraControl control{ 1.0F };
        control.Update(Frame(CameraKind::Pan));
        constexpr f32 HALF = 0.5F;
        CheckAt(control, (traits.view.min + traits.view.max) * HALF); // its centre
    }
    CHECK(still == 2); // painted and cells
}

TEST_CASE("dragging moves the world with the pointer") {
    constexpr core::Vec2 FROM{ .x = 1'000.0F, .y = 500.0F };
    constexpr core::Vec2 DROPPED{ .x = 900.0F, .y = 500.0F }; // 100 pixels left
    for (const f32 zoom : { HALF_ZOOM, DOUBLE_ZOOM }) {
        CAPTURE(zoom);
        app::CameraControl control{ zoom };
        control.Update(Frame(CameraKind::Pan));
        const gfx::Camera before = control.Camera();
        app::CameraInput drag = Frame(CameraKind::Pan);
        drag.dragFrom = FROM;
        drag.cursor = DROPPED;
        control.Update(drag);
        // The world point that was under the pointer is under it still: the centre moved 100 pixels' worth of world.
        const core::Vec2 grabbed = app::WindowToWorld(before, FROM, WIDTH, HEIGHT);
        const core::Vec2 held = app::WindowToWorld(control.Camera(), DROPPED, WIDTH, HEIGHT);
        CHECK(held.x == doctest::Approx(grabbed.x));
        CHECK(held.y == doctest::Approx(grabbed.y));
        CheckAt(control, { .x = before.centre.x + (100.0F / zoom), .y = before.centre.y });
        CHECK(control.Camera().zoom == zoom);
    }
}

TEST_CASE("edge pan starts only inside the edge band and moves the same screens per second at every zoom") {
    constexpr f32 DIAGONAL = std::numbers::sqrt2_v<f32> / 2.0F;
    struct Sample {
        core::Vec2 cursor;
        core::Vec2 direction; // where it pans, in steps
    };
    const std::array samples{
        Sample{ .cursor = { .x = 0.0F, .y = 500.0F }, .direction = { .x = -1.0F, .y = 0.0F } },         // the left edge
        Sample{ .cursor = { .x = BAND - 1.0F, .y = 500.0F }, .direction = { .x = -1.0F, .y = 0.0F } },  // just inside it
        Sample{ .cursor = { .x = BAND + 1.0F, .y = 500.0F }, .direction = {} },                         // just outside
        Sample{ .cursor = { .x = WIDTH - 1.0F, .y = 500.0F }, .direction = { .x = 1.0F, .y = 0.0F } },  // the right edge
        Sample{ .cursor = { .x = 900.0F, .y = 0.0F }, .direction = { .x = 0.0F, .y = -1.0F } },         // the top
        Sample{ .cursor = { .x = 900.0F, .y = HEIGHT - BAND - 1.0F }, .direction = {} },                // above the bottom band
        Sample{ .cursor = { .x = 900.0F, .y = HEIGHT - 1.0F }, .direction = { .x = 0.0F, .y = 1.0F } }, // the bottom
        Sample{ .cursor = WINDOW_CENTRE, .direction = {} },                                             // the middle
        Sample{ .cursor = { .x = WIDTH - 1.0F, .y = HEIGHT - 1.0F },
                .direction = { .x = DIAGONAL, .y = DIAGONAL } }, // a corner: no faster
    };
    for (const f32 zoom : { HALF_ZOOM, 1.0F, DOUBLE_ZOOM }) {
        for (const Sample& sample : samples) {
            CAPTURE(zoom);
            CAPTURE(sample.cursor.x);
            CAPTURE(sample.cursor.y);
            app::CameraControl control{ zoom };
            control.Update(Frame(CameraKind::Pan));
            const core::Vec2 before = control.Camera().centre;
            app::CameraInput edge = Frame(CameraKind::Pan);
            edge.cursor = sample.cursor;
            control.Update(edge);
            CheckAt(control, before + (sample.direction * PanStep(zoom)));
        }
    }
}

TEST_CASE("edge pan stops while the cursor is outside the window, or edge pan is off") {
    app::CameraInput away = Frame(CameraKind::Pan);
    away.cursor = std::nullopt; // over another window
    app::CameraInput leftOf = Frame(CameraKind::Pan);
    leftOf.cursor = core::Vec2{ .x = -PAST, .y = LEFT_EDGE.y };
    app::CameraInput rightOf = Frame(CameraKind::Pan);
    rightOf.cursor = core::Vec2{ .x = WIDTH + PAST, .y = LEFT_EDGE.y };
    app::CameraInput below = Frame(CameraKind::Pan);
    below.cursor = core::Vec2{ .x = WINDOW_CENTRE.x, .y = HEIGHT }; // just past the last row of pixels
    app::CameraInput off = Frame(CameraKind::Pan);
    off.cursor = LEFT_EDGE;
    off.edgePan = false; // settings.yaml's edge_pan
    app::CameraInput unfocused = Frame(CameraKind::Pan);
    unfocused.cursor = LEFT_EDGE;
    unfocused.focused = false;
    for (const app::CameraInput& input : { away, leftOf, rightOf, below, off, unfocused }) {
        app::CameraControl control{ 1.0F };
        control.Update(Frame(CameraKind::Pan));
        control.Update(input);
        CheckAt(control, gfx::REFERENCE_CENTRE);
    }
}

TEST_CASE("edge pan waits until the cursor has been inside the window clear of the edge band") {
    app::CameraControl control{ 1.0F };
    app::CameraInput frame = Frame(CameraKind::Roam);
    frame.followed = PLAYER;
    frame.cursor = std::nullopt; // over another window
    control.Update(frame);
    frame.cursor = LEFT_EDGE; // arriving across the window's edge
    control.Update(frame);
    CheckAt(control, PLAYER);
    CHECK_FALSE(control.Free()); // still following
    frame.cursor = WINDOW_CENTRE;
    control.Update(frame);
    frame.cursor = LEFT_EDGE; // pushed to the edge from inside
    control.Update(frame);
    CHECK(control.Free());
    CheckAt(control, PLAYER + (RIGHT * -PanStep(1.0F)));
}

TEST_CASE("regaining the focus disarms edge pan until the cursor is clear of the edge band") {
    app::CameraInput unfocused = Frame(CameraKind::Pan);
    unfocused.focused = false;
    app::CameraInput edge = Frame(CameraKind::Pan);
    edge.cursor = LEFT_EDGE;
    // Seen unfocused in a frame, or told while no frame was drawn (minimised).
    for (const bool drawnUnfocused : { true, false }) {
        CAPTURE(drawnUnfocused);
        app::CameraControl control{ 1.0F };
        control.Update(Frame(CameraKind::Pan)); // armed: the cursor in the middle
        if (drawnUnfocused) {
            control.Update(unfocused);
        }
        else {
            control.LoseFocus();
        }
        control.Update(edge);
        CheckAt(control, gfx::REFERENCE_CENTRE);
        control.Update(Frame(CameraKind::Pan));
        control.Update(edge);
        CheckAt(control, gfx::REFERENCE_CENTRE + (RIGHT * -PanStep(1.0F)));
    }
}

TEST_CASE("a snap back pressed while the camera holds still applies once it may move") {
    app::CameraControl control{ 1.0F };
    app::CameraInput frame = Frame(CameraKind::Roam);
    frame.followed = PLAYER;
    frame.pan = RIGHT;
    control.Update(frame);
    REQUIRE(control.Free());
    frame.pan = {};
    frame.still = true; // a calendar step's transition shows
    control.SnapBack();
    control.Update(frame);
    CHECK(control.Free());
    frame.still = false;
    frame.followed = WALKED;
    control.Update(frame);
    CHECK_FALSE(control.Free());
    CheckAt(control, WALKED);
    // One pressed as a scene change arrives is dropped with the old scene: the new one starts afresh anyway. The change
    // arrives while the camera holds still, so a snap back kept would still wait and undo the first pan after it.
    control.SnapBack();
    frame.change = 2;
    frame.still = true;
    control.Update(frame);
    frame.still = false;
    frame.pan = RIGHT;
    control.Update(frame);
    CHECK(control.Free());
}

TEST_CASE("the middle button drags the camera, and the right one outside combat") {
    CHECK(app::DragsCamera(app::Control::DragCamera, false));
    CHECK(app::DragsCamera(app::Control::DragCamera, true)); // a following scene ignores the drag
    CHECK(app::DragsCamera(app::Control::Secondary, false));
    CHECK_FALSE(app::DragsCamera(app::Control::Secondary, true)); // it casts the spender there
    CHECK_FALSE(app::DragsCamera(app::Control::Primary, false));  // the left stays free for selecting
}

TEST_CASE("a drag ends when focus is lost") {
    constexpr core::Vec2 PRESSED{ .x = 1'000.0F, .y = 500.0F };
    constexpr core::Vec2 MOVED{ .x = 950.0F, .y = 520.0F };
    constexpr core::Vec2 LATER{ .x = 900.0F, .y = 540.0F };
    app::Drag drag;
    drag.Press(app::Control::DragCamera, PRESSED);
    const std::optional<core::Vec2> first = drag.Take(MOVED, true, WIDTH, HEIGHT);  // this frame's movement starts at the press
    const std::optional<core::Vec2> second = drag.Take(LATER, true, WIDTH, HEIGHT); // the next where the last ended
    const std::optional<core::Vec2> unfocusedFrom = drag.Take(LATER, false, WIDTH, HEIGHT); // focus lost: it ends
    const std::optional<core::Vec2> refocused = drag.Take(MOVED, true, WIDTH, HEIGHT);      // and stays ended
    REQUIRE(first.has_value());
    CHECK(first.value_or(core::Vec2{}).x == PRESSED.x);
    REQUIRE(second.has_value());
    CHECK(second.value_or(core::Vec2{}).x == MOVED.x);
    CHECK_FALSE(unfocusedFrom.has_value());
    CHECK_FALSE(refocused.has_value());
    // Nor does the camera move by a drag given while the window is unfocused.
    app::CameraControl control{ 1.0F };
    control.Update(Frame(CameraKind::Pan));
    app::CameraInput unfocused = Frame(CameraKind::Pan);
    unfocused.dragFrom = PRESSED;
    unfocused.cursor = MOVED;
    unfocused.focused = false;
    control.Update(unfocused);
    CheckAt(control, gfx::REFERENCE_CENTRE);
}

TEST_CASE("a drag ends when the window loses focus while no frame is drawn") {
    constexpr core::Vec2 PRESSED{ .x = 1'000.0F, .y = 500.0F };
    app::Drag drag;
    drag.Press(app::Control::DragCamera, PRESSED);
    drag.End(); // minimised with the button down: its release never reaches the window
    const std::optional<core::Vec2> restored = drag.Take(PRESSED, true, WIDTH, HEIGHT);
    CHECK_FALSE(restored.has_value());
}

TEST_CASE("a drag ends when the pointer leaves the window") {
    constexpr core::Vec2 PRESSED{ .x = 1'000.0F, .y = 500.0F };
    constexpr core::Vec2 OUTSIDE{ .x = -10.0F, .y = 500.0F }; // a captured mouse past the window's edge
    for (const std::optional<core::Vec2> left : { std::optional<core::Vec2>{}, std::optional{ OUTSIDE } }) {
        app::Drag drag;
        drag.Press(app::Control::DragCamera, PRESSED);
        const std::optional<core::Vec2> leaving = drag.Take(left, true, WIDTH, HEIGHT);
        const std::optional<core::Vec2> back = drag.Take(PRESSED, true, WIDTH, HEIGHT); // over the window again: still ended
        CHECK_FALSE(leaving.has_value());
        CHECK_FALSE(back.has_value());
    }
}

TEST_CASE("a drag ends when the button that started it is released") {
    constexpr core::Vec2 PRESSED{ .x = 1'000.0F, .y = 500.0F };
    app::Drag drag;
    drag.Press(app::Control::Secondary, PRESSED);
    static_cast<void>(drag.Release(app::Control::DragCamera, PRESSED)); // another button: the drag goes on
    const std::optional<core::Vec2> goingOn = drag.Take(PRESSED, true, WIDTH, HEIGHT);
    static_cast<void>(drag.Release(app::Control::Secondary, PRESSED));
    const std::optional<core::Vec2> ended = drag.Take(PRESSED, true, WIDTH, HEIGHT);
    CHECK(goingOn.has_value());
    CHECK_FALSE(ended.has_value());
}

TEST_CASE("a middle click that drags nothing snaps back, as a mouse's snap back") {
    constexpr core::Vec2 PRESSED{ .x = 1'000.0F, .y = 500.0F };
    constexpr core::Vec2 JITTER{ .x = 1'002.0F, .y = 501.0F }; // within app::CLICK_SLOP_PIXELS: a hand's tremor
    constexpr core::Vec2 DRAGGED{ .x = 1'050.0F, .y = 500.0F };
    app::Drag still;
    still.Press(app::Control::DragCamera, PRESSED);
    static_cast<void>(still.Take(JITTER, true, WIDTH, HEIGHT));
    CHECK(still.Release(app::Control::DragCamera, JITTER));
    // A drag, even one brought back to where it began, is a drag.
    app::Drag back;
    back.Press(app::Control::DragCamera, PRESSED);
    static_cast<void>(back.Take(DRAGGED, true, WIDTH, HEIGHT));
    static_cast<void>(back.Take(PRESSED, true, WIDTH, HEIGHT));
    CHECK_FALSE(back.Release(app::Control::DragCamera, PRESSED));
    // Moved between the last frame and the release.
    app::Drag quick;
    quick.Press(app::Control::DragCamera, PRESSED);
    CHECK_FALSE(quick.Release(app::Control::DragCamera, DRAGGED));
    // The right button's click casts or selects; it never snaps back.
    app::Drag right;
    right.Press(app::Control::Secondary, PRESSED);
    CHECK_FALSE(right.Release(app::Control::Secondary, PRESSED));
    // A drag the window ended (focus lost) leaves no click to release.
    app::Drag ended;
    ended.Press(app::Control::DragCamera, PRESSED);
    ended.End();
    CHECK_FALSE(ended.Release(app::Control::DragCamera, PRESSED));
}

TEST_CASE("in a roaming scene, panning frees the camera and snap back follows again") {
    app::CameraInput keys = Frame(CameraKind::Roam);
    keys.pan = RIGHT;
    app::CameraInput edge = Frame(CameraKind::Roam);
    edge.cursor = LEFT_EDGE;
    app::CameraInput drag = Frame(CameraKind::Roam);
    drag.dragFrom = WINDOW_CENTRE;
    drag.cursor = WINDOW_CENTRE + (RIGHT * -PAST);
    for (app::CameraInput panned : { keys, edge, drag }) {
        app::CameraControl control{ 1.0F };
        app::CameraInput following = Frame(CameraKind::Roam);
        following.followed = PLAYER;
        control.Update(following);
        CheckAt(control, PLAYER);
        CHECK_FALSE(control.Free());
        panned.followed = PLAYER;
        control.Update(panned);
        CHECK(control.Free());
        CHECK(control.Camera().centre.x != doctest::Approx(PLAYER.x)); // panned off the player
        const core::Vec2 left = control.Camera().centre;
        following.followed = WALKED;
        control.Update(following);
        CheckAt(control, left); // free: where the player left it, though the player walked on
        control.SnapBack();
        control.Update(following);
        CHECK_FALSE(control.Free());
        CheckAt(control, WALKED);
    }
}

TEST_CASE("FollowedWithin moves the centre only by the foot's overshoot") {
    constexpr core::Vec2 BOX{ .x = 100.0F, .y = 50.0F };
    CheckPoint(app::FollowedWithin({}, { .x = 60.0F, .y = 20.0F }, BOX), { .x = 0.0F, .y = 0.0F });
    CheckPoint(app::FollowedWithin({}, { .x = 130.0F, .y = 0.0F }, BOX), { .x = 30.0F, .y = 0.0F });
    CheckPoint(app::FollowedWithin({}, { .x = 0.0F, .y = -80.0F }, BOX), { .x = 0.0F, .y = -30.0F });
    CheckPoint(app::FollowedWithin({}, { .x = -150.0F, .y = 70.0F }, BOX), { .x = -50.0F, .y = 20.0F });
    CheckPoint(app::FollowedWithin({}, { .x = 7.0F, .y = -9.0F }, {}), { .x = 7.0F, .y = -9.0F });
}

/// A window the reference size doesn't fit: 1.2 world units to a pixel at zoom 1, so a box in pixels differs from one in units.
constexpr i32 SMALL_WIDTH = 1'600;
constexpr i32 SMALL_HEIGHT = 900;
constexpr f32 UNITS_PER_PIXEL = 1.2F;

/// How far the roaming camera lets the foot stray from the centre, per axis, at zoom 1 in SMALL_WIDTH by SMALL_HEIGHT.
constexpr f32 BOX_HALF_X = static_cast<f32>(SMALL_WIDTH) * app::FOLLOW_BOX_SHARE / 2.0F * UNITS_PER_PIXEL;
constexpr f32 BOX_HALF_Y = static_cast<f32>(SMALL_HEIGHT) * app::FOLLOW_BOX_SHARE / 2.0F * UNITS_PER_PIXEL;

/// A frame of the roaming scene in a window `width` by `height`, the foot at `foot`.
app::CameraInput RoamFrame(i32 width, i32 height, core::Vec2 foot) {
    app::CameraInput frame = Frame(CameraKind::Roam);
    frame.width = width;
    frame.height = height;
    frame.followed = foot;
    return frame;
}

/// Where a roaming camera that started on PLAYER centres after the foot walks to `foot`.
core::Vec2 RoamedTo(core::Vec2 foot) {
    app::CameraControl control{ 1.0F };
    control.Update(RoamFrame(SMALL_WIDTH, SMALL_HEIGHT, PLAYER));
    control.Update(RoamFrame(SMALL_WIDTH, SMALL_HEIGHT, foot));
    return control.Camera().centre;
}

TEST_CASE("a roaming camera holds still while the cultivator walks inside the box") {
    CheckPoint(RoamedTo(PLAYER + core::Vec2{ .x = BOX_HALF_X - 20.0F, .y = 0.0F }), PLAYER);
    CheckPoint(RoamedTo(PLAYER + core::Vec2{ .x = 0.0F, .y = BOX_HALF_Y }), PLAYER);
}

TEST_CASE("a roaming camera moves by the overshoot when the cultivator leaves the box") {
    constexpr f32 OVER = 100.0F;
    CheckPoint(RoamedTo(PLAYER + core::Vec2{ .x = BOX_HALF_X + OVER, .y = 0.0F }), PLAYER + core::Vec2{ .x = OVER, .y = 0.0F });
    CheckPoint(RoamedTo(PLAYER - core::Vec2{ .x = BOX_HALF_X + OVER, .y = 0.0F }), PLAYER - core::Vec2{ .x = OVER, .y = 0.0F });
    CheckPoint(RoamedTo(PLAYER + core::Vec2{ .x = 0.0F, .y = BOX_HALF_Y + OVER }), PLAYER + core::Vec2{ .x = 0.0F, .y = OVER });
    CheckPoint(RoamedTo(PLAYER - core::Vec2{ .x = 0.0F, .y = BOX_HALF_Y + OVER }), PLAYER - core::Vec2{ .x = 0.0F, .y = OVER });
}

TEST_CASE("zooming in pulls the camera only by the foot's overshoot of the smaller box") {
    app::CameraControl control{ 1.0F };
    control.Update(RoamFrame(SMALL_WIDTH, SMALL_HEIGHT, PLAYER));
    const core::Vec2 foot = PLAYER + core::Vec2{ .x = BOX_HALF_X, .y = 0.0F }; // at the box's edge
    const app::CameraInput frame = RoamFrame(SMALL_WIDTH, SMALL_HEIGHT, foot);
    control.Update(frame);
    REQUIRE(control.Camera().centre.x == doctest::Approx(PLAYER.x));
    f32 before = control.Camera().centre.x;
    for (i32 notch = 0; notch < 4; ++notch) {
        control.Zoom(1.0F);
        control.Update(frame);
        const f32 centre = control.Camera().centre.x;
        CHECK(foot.x - centre == doctest::Approx(BOX_HALF_X / control.Camera().zoom));
        CHECK(centre <= foot.x);
        CHECK(centre >= before);
        before = centre;
    }
    CHECK(control.Camera().zoom > 1.0F);
}

TEST_CASE("a snap back and a scene change put the cultivator at the centre") {
    app::CameraControl control{ 1.0F };
    app::CameraInput frame = Frame(CameraKind::Roam);
    frame.followed = PLAYER;
    control.Update(frame);
    frame.followed = PLAYER + core::Vec2{ .x = 100.0F, .y = 0.0F };
    control.Update(frame);
    REQUIRE(control.Camera().centre.x == doctest::Approx(PLAYER.x));
    control.SnapBack();
    control.Update(frame);
    CheckAt(control, *frame.followed);
    frame.followed = WALKED;
    frame.change = 2;
    control.Update(frame);
    CheckAt(control, WALKED);
}

TEST_CASE("a minimised window centres the camera on the cultivator") {
    app::CameraControl control{ 1.0F };
    app::CameraInput frame = Frame(CameraKind::Roam);
    frame.width = 0;
    frame.height = 0;
    frame.followed = PLAYER;
    control.Update(frame);
    frame.followed = WALKED;
    control.Update(frame);
    CheckAt(control, WALKED);
    CHECK_FALSE(std::isnan(control.Camera().centre.x));
    CHECK_FALSE(std::isnan(control.Camera().centre.y));
}

TEST_CASE("a combat scene's camera still centres on the cultivator every frame") {
    app::CameraControl control{ 1.0F };
    app::CameraInput frame = Frame(CameraKind::Follow);
    frame.followed = PLAYER;
    control.Update(frame);
    frame.followed = PLAYER + core::Vec2{ .x = 300.0F, .y = 0.0F };
    control.Update(frame);
    CheckAt(control, *frame.followed);
}

TEST_CASE("walking doesn't re-attach a free camera") {
    app::CameraControl control{ 1.0F };
    app::CameraInput frame = Frame(CameraKind::Roam);
    frame.followed = PLAYER;
    frame.pan = RIGHT;
    control.Update(frame);
    const core::Vec2 left = control.Camera().centre;
    frame.pan = {};
    frame.move = DOWN; // walking, which in a roaming scene moves the player, not the camera
    frame.followed = WALKED;
    control.Update(frame);
    CHECK(control.Free());
    CheckAt(control, left);
}

TEST_CASE("a following scene ignores pan, drag, edge and snap back") {
    app::CameraControl control{ 1.0F };
    app::CameraInput frame = Frame(CameraKind::Follow);
    frame.followed = PLAYER;
    frame.move = RIGHT;
    frame.pan = DOWN;
    frame.cursor = core::Vec2{ .x = 0.0F, .y = 0.0F }; // a corner, in the edge band
    frame.dragFrom = WINDOW_CENTRE;
    control.Update(frame);
    CheckAt(control, PLAYER);
    frame.followed = WALKED;
    control.SnapBack();
    control.Update(frame);
    CheckAt(control, WALKED); // the player only, wherever it walks
    CHECK_FALSE(control.Free());
}

TEST_CASE("a still scene pans with Move and the pan keys") {
    app::CameraControl control{ 1.0F };
    app::CameraInput frame = Frame(CameraKind::Pan);
    frame.move = RIGHT;
    control.Update(frame);
    CheckAt(control, gfx::REFERENCE_CENTRE + (RIGHT * PanStep(1.0F)));
    frame.move = {};
    frame.pan = DOWN;
    control.Update(frame);
    CheckAt(control, gfx::REFERENCE_CENTRE + ((RIGHT + DOWN) * PanStep(1.0F)));
    frame.move = RIGHT;
    frame.pan = RIGHT; // both at once: no faster than one
    control.Update(frame);
    CheckAt(control, gfx::REFERENCE_CENTRE + (RIGHT + RIGHT + DOWN) * PanStep(1.0F));
    CHECK_FALSE(control.Free()); // it follows nothing to be freed from
    frame.move = {};
    frame.pan = {};
    control.SnapBack(); // back to the scene's own view
    control.Update(frame);
    CheckAt(control, gfx::REFERENCE_CENTRE);
}

TEST_CASE("a frame longer than the frame step limit pans no farther than the limit") {
    constexpr f32 STALL = 2.0F; // seconds, as after a stall
    constexpr f32 LIMIT = static_cast<f32>(app::FRAME_STEP_LIMIT_NS) / static_cast<f32>(core::NS_PER_SECOND);
    app::CameraControl control{ 1.0F };
    app::CameraInput frame = Frame(CameraKind::Pan);
    frame.pan = RIGHT;
    frame.seconds = STALL;
    control.Update(frame);
    CheckAt(control, gfx::REFERENCE_CENTRE + (RIGHT * (PanStep(1.0F) * LIMIT / SECONDS)));
}

TEST_CASE("each scene change starts from the scene's view, following, between scenes sharing sprites too") {
    constexpr f32 START_ZOOM = 0.6F; // the run's --zoom
    constexpr u64 FREED = 3;         // the change the camera is freed in
    app::CameraControl control{ START_ZOOM };
    app::CameraInput frame = Frame(CameraKind::Roam);
    frame.change = FREED;
    frame.followed = PLAYER;
    control.Update(frame);
    frame.pan = RIGHT;
    control.Zoom(1.0F);
    control.Update(frame);
    REQUIRE(control.Free());
    REQUIRE(control.Camera().zoom != doctest::Approx(START_ZOOM));
    // The next change enters a scene, maybe drawn with the same sprites (the camera never asks which): it starts afresh.
    frame.change = FREED + 1;
    frame.pan = {};
    frame.followed = WALKED;
    control.Update(frame);
    CHECK_FALSE(control.Free());
    CheckAt(control, WALKED);
    CHECK(control.Camera().zoom == START_ZOOM);
    // A scene that follows nothing starts at the reference view's centre.
    app::CameraInput still = Frame(CameraKind::Pan);
    still.change = FREED + 2;
    control.Update(still);
    CheckAt(control, gfx::REFERENCE_CENTRE);
    CHECK(control.Camera().zoom == START_ZOOM);
}

TEST_CASE("zoom stays within 0.25 and 2") {
    constexpr i32 FRAMES = 40;           // more than the notches need to reach either limit
    constexpr f32 FAR_IN = 30.0F;        // notches: from 1, the closest zoom is 5 away
    constexpr f32 FAR_OUT = -2 * FAR_IN; // and the farthest 10 from there
    app::CameraControl control{ 1.0F };
    control.Update(Frame(CameraKind::Pan));
    control.Zoom(FAR_IN);
    for (i32 frame = 0; frame < FRAMES; ++frame) {
        control.Update(Frame(CameraKind::Pan));
    }
    CHECK(control.Camera().zoom == gfx::MAX_ZOOM);
    control.Zoom(FAR_OUT);
    for (i32 frame = 0; frame < FRAMES; ++frame) {
        control.Update(Frame(CameraKind::Pan));
    }
    CHECK(control.Camera().zoom == gfx::MIN_ZOOM);
}

TEST_CASE("short frames zoom at most ZOOM_NOTCHES_PER_SECOND, so the cull margin holds at any frame rate") {
    // A 240 Hz display: eight frames to a notch at 30 a second. One notch a frame would zoom a flick of three notches
    // inside one 60 Hz publish interval, growing the view past CULL_MARGIN before a publish culls to it.
    constexpr f32 NOTCHES = 3.0F;
    constexpr i32 FRAMES_PER_NOTCH = 8;
    constexpr f32 HERTZ = app::ZOOM_NOTCHES_PER_SECOND * FRAMES_PER_NOTCH; // 240
    app::CameraInput fast = Frame(CameraKind::Pan);
    fast.seconds = 1.0F / HERTZ;
    app::CameraControl control{ 1.0F };
    control.Update(fast);
    control.Zoom(NOTCHES);
    control.Update(fast);
    CHECK(control.Camera().zoom == doctest::Approx(gfx::ZoomedBy(1.0F, 1.0F / FRAMES_PER_NOTCH))); // an eighth
    for (i32 frame = 1; frame < FRAMES_PER_NOTCH; ++frame) {
        control.Update(fast);
    }
    CHECK(control.Camera().zoom == doctest::Approx(gfx::ZoomedBy(1.0F, 1.0F))); // one notch in a thirtieth of a second
}

TEST_CASE("zoom takes one wheel notch a frame, and drops notches past its limit") {
    constexpr f32 NOTCHES = 3.0F;
    constexpr f32 PAST_CLOSEST = 20.0F; // notches, from about 1.5: the closest zoom is 2 away
    constexpr i32 FRAMES = 10;          // enough for the 2, not for all 20
    app::CameraControl control{ 1.0F };
    control.Update(Frame(CameraKind::Pan));
    control.Zoom(NOTCHES);
    control.Update(Frame(CameraKind::Pan));
    CHECK(control.Camera().zoom == doctest::Approx(gfx::ZoomedBy(1.0F, 1.0F))); // one notch, the rest waiting
    control.Update(Frame(CameraKind::Pan));
    control.Update(Frame(CameraKind::Pan));
    CHECK(control.Camera().zoom == doctest::Approx(gfx::ZoomedBy(1.0F, NOTCHES)));
    control.Update(Frame(CameraKind::Pan));
    CHECK(control.Camera().zoom == doctest::Approx(gfx::ZoomedBy(1.0F, NOTCHES))); // none left
    // At the closest zoom, notches further in are dropped: the next notch out zooms out at once.
    control.Zoom(PAST_CLOSEST);
    for (i32 frame = 0; frame < FRAMES; ++frame) {
        control.Update(Frame(CameraKind::Pan));
    }
    REQUIRE(control.Camera().zoom == gfx::MAX_ZOOM);
    control.Zoom(-1.0F);
    control.Update(Frame(CameraKind::Pan));
    CHECK(control.Camera().zoom == doctest::Approx(gfx::ZoomedBy(gfx::MAX_ZOOM, -1.0F)));
}

/// How far the roaming camera lets the foot stray from the centre across, at zoom 1 in Frame()'s WIDTH by HEIGHT window,
/// where a pixel is a world unit.
constexpr f32 FRAME_BOX_HALF_X = static_cast<f32>(WIDTH) * app::FOLLOW_BOX_SHARE / 2.0F;

TEST_CASE("the camera holds still while a calendar step's transition shows, and still follows") {
    app::CameraControl control{ 1.0F };
    app::CameraInput frame = Frame(CameraKind::Roam);
    frame.followed = PLAYER;
    control.Update(frame);
    frame.still = true;
    frame.pan = RIGHT;
    frame.cursor = LEFT_EDGE;
    frame.dragFrom = WINDOW_CENTRE;
    frame.followed = PLAYER + core::Vec2{ .x = FRAME_BOX_HALF_X + 100.0F, .y = 0.0F }; // past the box
    control.Zoom(1.0F);
    control.Update(frame);
    CHECK_FALSE(control.Free());
    CheckAt(control, PLAYER + core::Vec2{ .x = 100.0F, .y = 0.0F });
    CHECK(control.Camera().zoom == 1.0F); // the notch waits for the transition's end
    frame.still = false;
    frame.pan = {};
    frame.cursor = WINDOW_CENTRE;
    frame.dragFrom = std::nullopt;
    control.Update(frame);
    CHECK(control.Camera().zoom == doctest::Approx(gfx::ZoomedBy(1.0F, 1.0F)));
}

TEST_CASE("the camera path gives each segment's camera at its times") {
    constexpr core::Vec2 MIDWAY{ .x = 5'200.0F, .y = -2'900.0F }; // the player halfway along its walk
    constexpr core::Vec2 ELSEWHERE{ .x = 6'000.0F, .y = 0.0F };   // where the player is once the camera stops following
    constexpr f32 SCREEN = HEIGHT;                                // at zoom 1 a pixel is a world unit
    constexpr core::Vec2 PANNED{ .x = WALKED.x + (3.0F * SCREEN), .y = WALKED.y };
    constexpr f32 LABEL_ZOOM = 0.6F;
    struct Sample {
        const char* why = "";
        f32 seconds = 0.0F;
        core::Vec2 followed{};
        core::Vec2 centre{};
        f32 zoom = 1.0F;
        bool free = false;
    };
    const std::array samples{
        Sample{
            .why = "follow: its start", .seconds = 0.0F, .followed = PLAYER, .centre = PLAYER, .zoom = 1.0F, .free = false },
        Sample{
            .why = "follow: its middle", .seconds = 2.0F, .followed = MIDWAY, .centre = MIDWAY, .zoom = 1.0F, .free = false },
        Sample{ .why = "follow: its end", .seconds = 4.0F, .followed = WALKED, .centre = WALKED, .zoom = 1.0F, .free = false },
        Sample{ .why = "pan: a tenth in, from where the follow ended",
                .seconds = 4.4F,
                .followed = ELSEWHERE,
                .centre = WALKED + (RIGHT * (0.3F * SCREEN)),
                .zoom = 1.0F,
                .free = true },
        Sample{ .why = "pan: its middle, halfway across 3 screens",
                .seconds = 6.0F,
                .followed = ELSEWHERE,
                .centre = WALKED + (RIGHT * (1.5F * SCREEN)),
                .zoom = 1.0F,
                .free = true },
        Sample{ .why = "pan: its end, 3 screens across",
                .seconds = 8.0F,
                .followed = ELSEWHERE,
                .centre = PANNED,
                .zoom = 1.0F,
                .free = true },
        Sample{ .why = "zoom: a quarter in, zooming in",
                .seconds = 9.0F,
                .followed = ELSEWHERE,
                .centre = PANNED,
                .zoom = std::numbers::sqrt2_v<f32>,
                .free = true },
        Sample{ .why = "zoom: its middle, the closest",
                .seconds = 10.0F,
                .followed = ELSEWHERE,
                .centre = PANNED,
                .zoom = gfx::MAX_ZOOM,
                .free = true },
        Sample{ .why = "zoom: three quarters in, zooming out",
                .seconds = 11.0F,
                .followed = ELSEWHERE,
                .centre = PANNED,
                .zoom = std::numbers::sqrt2_v<f32> / 2.0F,
                .free = true },
        Sample{ .why = "zoom: its end, the farthest",
                .seconds = 12.0F,
                .followed = ELSEWHERE,
                .centre = PANNED,
                .zoom = gfx::MIN_ZOOM,
                .free = true },
        Sample{ .why = "widest view: its start, over the busiest region",
                .seconds = 12.5F,
                .followed = ELSEWHERE,
                .centre = game::WORLD_BUSIEST,
                .zoom = gfx::MIN_ZOOM,
                .free = true },
        Sample{ .why = "widest view: its middle",
                .seconds = 15.0F,
                .followed = ELSEWHERE,
                .centre = game::WORLD_BUSIEST,
                .zoom = gfx::MIN_ZOOM,
                .free = true },
        Sample{ .why = "widest view: its end",
                .seconds = 18.0F,
                .followed = ELSEWHERE,
                .centre = game::WORLD_BUSIEST,
                .zoom = gfx::MIN_ZOOM,
                .free = true },
        Sample{ .why = "labels: its start",
                .seconds = 18.5F,
                .followed = ELSEWHERE,
                .centre = game::WORLD_BUSIEST,
                .zoom = LABEL_ZOOM,
                .free = true },
        Sample{ .why = "labels: its middle",
                .seconds = 20.0F,
                .followed = ELSEWHERE,
                .centre = game::WORLD_BUSIEST,
                .zoom = LABEL_ZOOM,
                .free = true },
        Sample{ .why = "labels: its end, the path's last moment",
                .seconds = 22.0F,
                .followed = ELSEWHERE,
                .centre = game::WORLD_BUSIEST,
                .zoom = LABEL_ZOOM,
                .free = true },
    };
    app::CameraControl control{ 1.0F };
    for (const Sample& sample : samples) {
        CAPTURE(sample.why);
        app::CameraInput frame = Frame(CameraKind::Roam);
        frame.followed = sample.followed;
        frame.path = sample.seconds;
        frame.pan = RIGHT; // the player's pan: the path replaces it
        control.Update(frame);
        CheckAt(control, sample.centre);
        CHECK(control.Camera().zoom == doctest::Approx(sample.zoom));
        CHECK(control.Free() == sample.free);
    }
}

TEST_CASE("the camera path only zooms a combat scene, which keeps following") {
    constexpr f32 ZOOM_MIDDLE = 10.0F; // the zoom segment's middle: the closest zoom
    constexpr f32 WIDEST = 15.0F;      // the widest view, centred on the busiest region elsewhere
    app::CameraControl control{ 1.0F };
    app::CameraInput frame = Frame(CameraKind::Follow);
    frame.followed = PLAYER;
    frame.path = ZOOM_MIDDLE;
    control.Update(frame);
    CheckAt(control, PLAYER);
    CHECK(control.Camera().zoom == doctest::Approx(gfx::MAX_ZOOM));
    frame.followed = WALKED;
    frame.path = WIDEST;
    control.Update(frame);
    CheckAt(control, WALKED);
    CHECK(control.Camera().zoom == doctest::Approx(gfx::MIN_ZOOM));
    CHECK_FALSE(control.Free());
}

TEST_CASE("a still frame holds the camera path's pan and zoom, and still follows") {
    constexpr f32 FOLLOWING = 2.0F;
    constexpr f32 PANNING = 6.0F;
    constexpr f32 ZOOM_MIDDLE = 10.0F;
    constexpr core::Vec2 ELSEWHERE{ .x = 6'000.0F, .y = 0.0F };
    app::CameraControl control{ 1.0F };
    app::CameraInput frame = Frame(CameraKind::Roam);
    frame.followed = PLAYER;
    frame.path = 0.0F;
    control.Update(frame);
    frame.still = true;
    frame.followed = WALKED;
    frame.path = FOLLOWING;
    control.Update(frame);
    CheckAt(control, WALKED); // following goes on
    frame.followed = ELSEWHERE;
    frame.path = PANNING;
    control.Update(frame);
    CheckAt(control, WALKED); // no pan
    frame.path = ZOOM_MIDDLE;
    control.Update(frame);
    CHECK(control.Camera().zoom == 1.0F); // no zoom
    frame.still = false;
    control.Update(frame);
    CheckAt(control, WALKED); // the zoom segment holds where the camera was as it began
    CHECK(control.Camera().zoom == doctest::Approx(gfx::MAX_ZOOM));
}

TEST_CASE("a scene change during the camera path's pan pans on from the new scene's start") {
    constexpr f32 FOLLOW_END = 4.0F;
    constexpr f32 PAN_MIDDLE = 6.0F;
    constexpr f32 HALF_PAN = 1.5F * HEIGHT; // halfway across 3 screens, at zoom 1
    app::CameraControl control{ 1.0F };
    app::CameraInput frame = Frame(CameraKind::Roam);
    frame.followed = PLAYER;
    frame.path = FOLLOW_END;
    control.Update(frame);
    frame.path = PAN_MIDDLE;
    control.Update(frame);
    CheckAt(control, PLAYER + (RIGHT * HALF_PAN));
    frame.change = 2;
    frame.followed = WALKED;
    control.Update(frame);
    CheckAt(control, WALKED + (RIGHT * HALF_PAN));
}

TEST_CASE("the camera wants to move with no new event while a pan is held, notches or a snap back wait, or the edge pans") {
    const auto armed = [](CameraKind kind) {
        app::CameraControl control{ 1.0F };
        app::CameraInput frame = Frame(kind);
        frame.followed = PLAYER;
        control.Update(frame); // the cursor seen clear of the edge band
        return control;
    };
    struct Case {
        const char* why;
        CameraKind kind = CameraKind::Roam;
        core::Vec2 move{};
        core::Vec2 pan{};
        core::Vec2 cursor{};
        bool wants = false;
    };
    const std::array cases{
        Case{ .why = "at rest", .kind = CameraKind::Roam, .cursor = WINDOW_CENTRE, .wants = false },
        Case{ .why = "a pan held", .kind = CameraKind::Roam, .pan = RIGHT, .cursor = WINDOW_CENTRE, .wants = true },
        Case{ .why = "Move held in a still scene",
              .kind = CameraKind::Pan,
              .move = DOWN,
              .cursor = WINDOW_CENTRE,
              .wants = true },
        Case{ .why = "Move held in a roaming one: the walk, not the camera",
              .kind = CameraKind::Roam,
              .move = DOWN,
              .cursor = WINDOW_CENTRE,
              .wants = false },
        Case{ .why = "a pan held in a following scene",
              .kind = CameraKind::Follow,
              .pan = RIGHT,
              .cursor = WINDOW_CENTRE,
              .wants = false },
        Case{ .why = "the cursor resting in the edge band", .kind = CameraKind::Roam, .cursor = LEFT_EDGE, .wants = true },
    };
    for (const Case& sample : cases) {
        INFO(sample.why);
        const app::CameraControl control = armed(sample.kind);
        app::CameraInput next = Frame(sample.kind);
        next.followed = PLAYER;
        next.move = sample.move;
        next.pan = sample.pan;
        next.cursor = sample.cursor;
        CHECK(control.WantsToMove(next) == sample.wants);
    }
    app::CameraInput rest = Frame(CameraKind::Roam);
    rest.followed = PLAYER;
    app::CameraControl notches = armed(CameraKind::Roam);
    notches.Zoom(3.0F);
    CHECK(notches.WantsToMove(rest));
    app::CameraControl snap = armed(CameraKind::Roam);
    snap.SnapBack();
    CHECK(snap.WantsToMove(rest));
    app::CameraControl unarmed{ 1.0F };
    app::CameraInput arriving = rest;
    arriving.cursor = LEFT_EDGE; // came in across the edge: edge pan waits
    unarmed.Update(arriving);
    CHECK_FALSE(unarmed.WantsToMove(arriving));
    app::CameraInput path = rest;
    path.path = 1.0F;
    CHECK(armed(CameraKind::Roam).WantsToMove(path));
}

} // namespace
