#pragma once

/// @file
/// @ingroup gfx
/// What the GPU holds of the renderer's uploads, so an upload already held isn't made again.

#include "core/error.hpp"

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
