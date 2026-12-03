#include "core/cxx23.hpp" // IWYU pragma: keep
#include "gfx/uploads.hpp"

#include <doctest/doctest.h>

namespace {

constexpr u64 SNAPSHOT = 7;

/// A key as the renderer builds it: the hash of the frame's content, made only when the frame can repeat.
struct HashedKey {
    u64 content = 0;
    u64 unhashed = 0;
    [[nodiscard]] bool operator==(const HashedKey& other) const = default;
};

HashedKey KeyOf(gfx::UnhashedKeys& numbers, bool canRepeat, u64 content) {
    return { .content = canRepeat ? content : 0, .unhashed = numbers.Next(canRepeat) };
}

TEST_CASE("a running frame's key never equals the held one, even with the same inputs") {
    gfx::UnhashedKeys numbers;
    gfx::HeldUpload<HashedKey> held;
    held.Recorded(KeyOf(numbers, false, SNAPSHOT));
    held.Submitted(true);
    CHECK_FALSE(held.Holds(KeyOf(numbers, false, SNAPSHOT)));
}

TEST_CASE("a paused frame's key equals the held one of the same inputs, not of other inputs") {
    gfx::UnhashedKeys numbers;
    gfx::HeldUpload<HashedKey> held;
    held.Recorded(KeyOf(numbers, true, SNAPSHOT));
    held.Submitted(true);
    CHECK(held.Holds(KeyOf(numbers, true, SNAPSHOT)));
    CHECK_FALSE(held.Holds(KeyOf(numbers, true, SNAPSHOT + 1)));
}

TEST_CASE("the first paused frame after running uploads, and the first running frame after a pause does too") {
    gfx::UnhashedKeys numbers;
    gfx::HeldUpload<HashedKey> held;
    held.Recorded(KeyOf(numbers, false, SNAPSHOT));
    held.Submitted(true);
    CHECK_FALSE(held.Holds(KeyOf(numbers, true, SNAPSHOT)));
    held.Recorded(KeyOf(numbers, true, SNAPSHOT));
    held.Submitted(true);
    CHECK_FALSE(held.Holds(KeyOf(numbers, false, SNAPSHOT)));
}

TEST_CASE("a frame is presented only when it was drawn onto a swapchain texture with every upload copied") {
    CHECK(gfx::Presented(true, true, true));
    CHECK_FALSE(gfx::Presented(false, true, true)); // an upload failed: the picture lacks what changed
    CHECK_FALSE(gfx::Presented(true, false, true)); // a draw or submit failed
    CHECK_FALSE(gfx::Presented(true, true, false)); // no swapchain texture
    CHECK_FALSE(gfx::Presented(false, false, false));
}

TEST_CASE("an upload whose commands weren't submitted is uploaded again") {
    gfx::HeldUpload<u64> uploaded;
    uploaded.Recorded(SNAPSHOT);
    uploaded.Submitted(false);
    CHECK_FALSE(uploaded.Holds(SNAPSHOT));
}

TEST_CASE("an upload counts once its commands are submitted") {
    gfx::HeldUpload<u64> uploaded;
    uploaded.Recorded(SNAPSHOT);
    uploaded.Submitted(true);
    CHECK(uploaded.Holds(SNAPSHOT));
}

TEST_CASE("a forgotten upload is held no more, and nothing is held before the first") {
    gfx::HeldUpload<u64> uploaded;
    CHECK_FALSE(uploaded.HoldsAny());
    uploaded.Recorded(SNAPSHOT);
    uploaded.Submitted(true);
    CHECK(uploaded.HoldsAny());
    uploaded.Forget();
    CHECK_FALSE(uploaded.HoldsAny());
    CHECK_FALSE(uploaded.Holds(SNAPSHOT));
}

TEST_CASE("quad indices recorded in a cancelled frame are recorded again") {
    gfx::HeldUpload<u32> indices;
    indices.Recorded(64);
    indices.Submitted(false);
    CHECK_FALSE(indices.Holds(64));
}

TEST_CASE("quad indices held by a submitted frame stay held through a later failed one") {
    gfx::HeldUpload<u32> indices;
    indices.Recorded(64);
    indices.Submitted(true);
    indices.Submitted(false);
    CHECK(indices.Holds(64));
}

TEST_CASE("an upload held before a cancelled frame that recorded another is held no more") {
    constexpr u64 NEXT = SNAPSHOT + 1;
    gfx::HeldUpload<u64> uploaded;
    uploaded.Recorded(SNAPSHOT);
    uploaded.Submitted(true);
    uploaded.Recorded(NEXT);
    uploaded.Submitted(false);
    CHECK_FALSE(uploaded.Holds(SNAPSHOT));
    CHECK_FALSE(uploaded.Holds(NEXT));
}

TEST_CASE("an upload forgotten after its copy was recorded isn't held once its frame is submitted") {
    gfx::HeldUpload<u64> uploaded;
    uploaded.Recorded(SNAPSHOT);
    uploaded.Forget();
    uploaded.Submitted(true);
    CHECK_FALSE(uploaded.Holds(SNAPSHOT));
}

TEST_CASE("a buffer held for fewer quads isn't held for more") {
    gfx::HeldUpload<u32> indices;
    indices.Recorded(64);
    indices.Submitted(true);
    CHECK_FALSE(indices.Holds(128));
}

TEST_CASE("a frame repeats the texts it holds only when they were laid out from its inputs and stand still") {
    struct Case {
        const char* why;
        gfx::TextHold hold;
        bool repeats;
    };
    // Each sample after the first changes one thing about texts at rest in a frame of the game.
    const std::array cases{
        Case{ .why = "at rest",
              .hold = { .keyHeld = true,
                        .standalone = false,
                        .labelsSettled = true,
                        .captionsSettled = true,
                        .labelsWaiting = false },
              .repeats = true },
        Case{ .why = "laid out from other inputs",
              .hold = { .keyHeld = false,
                        .standalone = false,
                        .labelsSettled = true,
                        .captionsSettled = true,
                        .labelsWaiting = false },
              .repeats = false },
        Case{ .why = "a label still on its way",
              .hold = { .keyHeld = true,
                        .standalone = false,
                        .labelsSettled = false,
                        .captionsSettled = true,
                        .labelsWaiting = false },
              .repeats = false },
        Case{ .why = "a caption still fading in",
              .hold = { .keyHeld = true,
                        .standalone = false,
                        .labelsSettled = true,
                        .captionsSettled = false,
                        .labelsWaiting = false },
              .repeats = false },
        Case{ .why = "a label waiting its turn",
              .hold = { .keyHeld = true,
                        .standalone = false,
                        .labelsSettled = true,
                        .captionsSettled = true,
                        .labelsWaiting = true },
              .repeats = false },
        Case{ .why = "a capture, whatever moves",
              .hold = { .keyHeld = true,
                        .standalone = true,
                        .labelsSettled = false,
                        .captionsSettled = false,
                        .labelsWaiting = true },
              .repeats = true },
        Case{ .why = "no glyph pages: laid out again next frame",
              .hold = { .keyHeld = true,
                        .standalone = false,
                        .labelsSettled = false,
                        .captionsSettled = false,
                        .labelsWaiting = true,
                        .pagesMissing = true },
              .repeats = false },
        Case{ .why = "a capture from other inputs",
              .hold = { .keyHeld = false,
                        .standalone = true,
                        .labelsSettled = true,
                        .captionsSettled = true,
                        .labelsWaiting = false },
              .repeats = false },
    };
    for (const Case& sample : cases) {
        INFO(sample.why);
        CHECK(gfx::RepeatsTexts(sample.hold) == sample.repeats);
    }
}

TEST_CASE("texts are settled only once no label or caption is still on its way") {
    struct Case {
        const char* why;
        gfx::TextHold laid;
        bool settled;
    };
    const std::array cases{
        Case{ .why = "at rest",
              .laid = { .labelsSettled = true, .captionsSettled = true, .labelsWaiting = false },
              .settled = true },
        Case{ .why = "a label fading or gliding",
              .laid = { .labelsSettled = false, .captionsSettled = true, .labelsWaiting = false },
              .settled = false },
        Case{ .why = "a caption fading in or held back for its glyphs",
              .laid = { .labelsSettled = true, .captionsSettled = false, .labelsWaiting = false },
              .settled = false },
        Case{ .why = "a label waiting its turn",
              .laid = { .labelsSettled = true, .captionsSettled = true, .labelsWaiting = true },
              .settled = false },
        Case{ .why = "nothing laid out yet", .laid = {}, .settled = false },
        Case{ .why = "no glyph pages, so nothing laid out: nothing on its way",
              .laid = { .labelsSettled = false, .captionsSettled = false, .labelsWaiting = true, .pagesMissing = true },
              .settled = true },
        Case{ .why = "laid out from other inputs, at rest",
              .laid = { .keyHeld = false,
                        .standalone = false,
                        .labelsSettled = true,
                        .captionsSettled = true,
                        .labelsWaiting = false },
              .settled = true },
    };
    for (const Case& sample : cases) {
        INFO(sample.why);
        CHECK(gfx::TextsSettled(sample.laid) == sample.settled);
    }
}

TEST_CASE("a capture whose upload failed is cancelled and fails with the upload's error") {
    bool cancelled = false;
    bool drawn = false;
    const std::expected<i32, core::Error> captured = gfx::AfterUpload(
        std::unexpected{ core::Error{ "no upload" } },
        [&cancelled] { cancelled = true; },
        [&drawn]() -> std::expected<i32, core::Error> {
            drawn = true;
            return 0;
        }
    );
    REQUIRE_FALSE(captured);
    CHECK(captured.error().message == "no upload");
    CHECK(cancelled);
    CHECK_FALSE(drawn);
}

} // namespace
