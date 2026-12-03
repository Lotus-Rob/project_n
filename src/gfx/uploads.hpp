#pragma once

/// @file
/// @ingroup gfx
/// What the GPU holds of the renderer's uploads, so an upload already held isn't made again.

#include "core/error.hpp"
#include "core/types.hpp"

#include <concepts>
#include <expected>
#include <optional>
#include <utility>

namespace gfx {

/// What one upload the renderer makes once, or once per key, holds on the GPU. A recorded copy counts only once its
/// command buffer is submitted, so a frame that fails to submit, or is cancelled, uploads it again.
template<std::equality_comparable Key>
class HeldUpload {
public:
    /// Whether the GPU holds `key`'s upload, so drawing it needs no upload.
    [[nodiscard]] bool Holds(const Key& key) const {
        return m_held == key;
    }

    /// Whether anything is held at all, of whatever key.
    [[nodiscard]] bool HoldsAny() const {
        return m_held.has_value();
    }

    /// Whatever was held is gone, as when the target it was copied into is made anew, and a copy recorded in the command
    /// buffer not yet submitted won't count either: what it copied isn't what the frame wants held.
    void Forget() {
        m_held.reset();
        m_recorded.reset();
    }

    /// A copy of `key`'s upload was recorded into a command buffer not yet submitted.
    void Recorded(Key key) {
        m_recorded = std::move(key);
    }

    /// The command buffer of the last Recorded() copy was `submitted`, or failed to be: a failed or cancelled one
    /// forgets the record, and what was held too when a copy was recorded, as a target the GPU cycles on a copy may hold
    /// neither after it. One without a recorded copy keeps what was held.
    void Submitted(bool submitted) {
        if (submitted && m_recorded) {
            m_held = std::move(m_recorded);
        }
        else if (m_recorded) {
            m_held.reset();
        }
        m_recorded.reset();
    }

private:
    std::optional<Key> m_held = std::nullopt;
    std::optional<Key> m_recorded = std::nullopt;
};

/// Numbers for the keys of uploads whose hashed fields are made only for frames that can repeat. Every key is built once
/// per Upload, so a fresh number per key keeps a frame that can't repeat unequal to every other key, held or built after.
class UnhashedKeys {
public:
    /// The number for a key built now: 0 for a frame that `canRepeat` (its key is hashed and compares by content), else
    /// one no earlier number was, so the key equals none.
    [[nodiscard]] u64 Next(bool canRepeat) {
        return canRepeat ? 0 : ++m_last;
    }

private:
    u64 m_last = 0;
};

/// What decides whether a frame draws the texts the GPU holds again instead of laying them out anew.
struct TextHold {
    /// The GPU holds texts laid out from the frame's inputs (all but the frame clock).
    bool keyHeld = false;
    /// The frame is a capture: its labels and captions are laid out from nothing, the same each time.
    bool standalone = false;
    /// The last layout's labels stood still (LabelPass::Settled()).
    bool labelsSettled = false;
    /// The last layout's captions showed whole (CaptionFades::Settled()).
    bool captionsSettled = false;
    /// A label of the last layout waited its turn for the layout budget.
    bool labelsWaiting = false;
    /// The glyph pages couldn't be made, so nothing was laid out (the frame reported why); the next frame tries again.
    bool pagesMissing = false;
};

/// Whether the texts `laid` out last stood still: no label fading, cross-fading, gliding or waiting its turn, no caption
/// held back or fading in; its keyHeld and standalone don't count. Until they do, the next frame draws them further on.
/// Missing glyph pages count as still: nothing was laid out to move on, and a paused game drawing at its cap to retry
/// would only fail again, frame after frame, until something else asks for a frame.
[[nodiscard]] constexpr bool TextsSettled(const TextHold& laid) {
    return laid.pagesMissing || (laid.labelsSettled && laid.captionsSettled && !laid.labelsWaiting);
}

/// Whether a frame draws the texts the GPU holds again: only those laid out from its inputs, and then for a capture, or once
/// their labels and captions stood still with no label waiting its turn; the frame clock moves anything still on its way.
/// Never after missing glyph pages, which laid nothing out.
[[nodiscard]] constexpr bool RepeatsTexts(const TextHold& hold) {
    return hold.keyHeld && (hold.standalone || (!hold.pagesMissing && TextsSettled(hold)));
}

/// Whether a frame put a picture on the screen: it was drawn (`drawn`) onto a swapchain texture (`swapchain`), and
/// every upload it needed was copied (`uploaded`); a picture lacking what an upload failed to copy isn't the one the
/// frame's inputs ask for, so a paused game draws again to retry.
[[nodiscard]] constexpr bool Presented(bool uploaded, bool drawn, bool swapchain) {
    return uploaded && drawn && swapchain;
}

/// A capture's steps after recording its upload: `rest()` only if the upload was `copied`; otherwise `cancel()`s the
/// capture's command buffer and returns the upload's error, not a picture of the backdrop alone.
template<typename Cancel, typename Rest>
auto AfterUpload(std::expected<void, core::Error> copied, Cancel cancel, Rest rest) -> decltype(rest()) {
    if (!copied) {
        cancel();
        return std::unexpected{ std::move(copied.error()) };
    }
    return rest();
}

} // namespace gfx
