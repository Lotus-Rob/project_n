#pragma once

/// @file
/// @ingroup core
/// How a save or a load went, in the few kinds the player is told about; the log gets the full
/// reason.

#include "core/types.hpp"

#include <string>

namespace core {

/// Why a save wasn't written.
enum class SaveFailure : u8 {
    NoFolder,   ///< There is no folder for saves.
    DiskFull,   ///< The disk is full.
    NotAllowed, ///< The save folder or file can't be written.
    Other,      ///< Anything else; the log says what.
};

/// Why a load was refused, as the player is told.
enum class LoadFailure : u8 {
    NoFolder,     ///< There is no folder for saves.
    NoSave,       ///< There is no save to read.
    Damaged,      ///< The file can't be read back as it was written.
    OtherVersion, ///< The save was written by another version of the game.
    OtherWorld,   ///< The save's world doesn't match the world this game builds.
    Malformed,    ///< The save reads but doesn't hold a state the game can apply.
};

/// A refused load: the kind the player is told and the log's full reason.
struct LoadRefusal {
    LoadFailure kind = LoadFailure::Malformed; ///< What the player is told.
    std::string message;                       ///< The full reason, for the log.
};

} // namespace core
