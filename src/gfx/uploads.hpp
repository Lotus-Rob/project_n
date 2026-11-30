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

/// A snapshot as the renderer tells snapshots apart: wall ticks never repeat within an epoch.
struct SnapshotId {
    /// Its timeline.
    u64 epoch = 0;
    /// Its wall tick.
    u64 wallTick = 0;

    /// The same snapshot.
    friend bool operator==(const SnapshotId&, const SnapshotId&) = default;
};

/// What one upload the renderer makes once, or once per key, holds on the GPU. A recorded copy counts only once its
/// command buffer is submitted, so a frame that fails to submit, or is cancelled, uploads it again.
template<std::equality_comparable Key>
class HeldUpload {
public:
    /// Whether the GPU holds `key`'s upload, so drawing it needs no upload.
    [[nodiscard]] bool Holds(const Key& key) const {
        return m_held == key;
    }

    /// A copy of `key`'s upload was recorded into a command buffer not yet submitted.
    void Recorded(Key key) {
        m_recorded = std::move(key);
    }

    /// The command buffer of the last Recorded() copy was `submitted`, or failed to be: a failed or cancelled one
    /// forgets the record, never what was held.
    void Submitted(bool submitted) {
        if (submitted && m_recorded) {
            m_held = std::move(m_recorded);
        }
        m_recorded.reset();
    }

private:
    std::optional<Key> m_held = std::nullopt;
    std::optional<Key> m_recorded = std::nullopt;
};

/// Which snapshot's instances are in the storage buffer.
using UploadedSnapshot = HeldUpload<SnapshotId>;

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
