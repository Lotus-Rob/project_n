#pragma once

/// @file
/// The seals for tests of a host: those of a snapshot raised in play (the arena scene also publishes its showcase seals,
/// core::Seal::showcase, and every walkable scene its portal, game::PORTAL_SEAL, which are scene content), and the shipped
/// looks (its target links game, data and platform, as support/manifest.hpp's does).

#include "core/frame.hpp"
#include "core/seal.hpp"
#include "core/seals.hpp"
#include "data/seals.hpp"
#include "game/scene.hpp"
#include "platform/paths.hpp"
#include "support/manifest.hpp"

#include <algorithm>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <iterator>
#include <utility>
#include <vector>

namespace test {

/// The seals of `snapshot` raised in play, in its order: all but its showcase seals and its portal.
[[nodiscard]] inline std::vector<core::Seal> RaisedSeals(const core::Snapshot& snapshot) {
    std::vector<core::Seal> raised;
    std::ranges::copy_if(snapshot.seals, std::back_inserter(raised), [](const core::Seal& seal) {
        return !seal.showcase && seal.key != game::PORTAL_SEAL;
    });
    return raised;
}

/// assets/data/seals.yaml, read against the shipped manifest (TestManifest()); a test binary that can't read it stops at
/// once, as TestManifest() does (data_tests' "the shipped seals table loads clean" says why).
[[nodiscard]] inline core::Seals ShippedSeals() {
    std::expected<core::Seals, core::Error> seals =
        platform::AssetsDirectory().and_then([](const std::filesystem::path& assets) {
            return data::LoadSeals(assets / "data", *TestManifest());
        });
    if (!seals) {
        std::abort(); // every test after would fail for the same reason
    }
    return std::move(*seals);
}

/// `seals` with a script on the first layer of the seal `key` drawing `sprite`, which a scene that doesn't load it would
/// draw unloaded; unchanged when the table has no such seal.
[[nodiscard]] inline core::Seals WithScriptOf(core::Seals seals, core::SealKey key, core::atlas::SpriteId sprite) {
    const auto look = std::ranges::find(seals.looks, key, &std::pair<core::SealKey, core::SealLook>::first);
    if (look == seals.looks.end()) {
        return seals;
    }
    seals.glyphSets.push_back({ sprite });
    look->second.layers.front().parts.push_back(
        { .kind = core::SealPartKind::Script, .glyphSet = static_cast<u32>(seals.glyphSets.size() - 1) }
    );
    return seals;
}

} // namespace test
