#pragma once
#include "core/Audio.hpp"
#include "core/Material.hpp"

namespace carnage {

// What a footstep sounds like on a surface. Packed snow and ice crunch; everything else is the plain thump.
// (Wet tarmac, tile and the rest still share the one sound: only the outdoors that the game is about needs
// to feel different underfoot.)
constexpr audio::Sfx footstepFor(Material ground) {
    return (ground == Material::SnowPacked || ground == Material::WaterIce) ? audio::Sfx::SnowStep : audio::Sfx::Footstep;
}

} // namespace carnage
