#pragma once

#include "game/maps/skinned_gltf.h"

namespace ose::maps {

// Original blockout humanoid used as the remote-player skeletal placeholder.
// Vertices are authored in joint-local space, so GPU skinning only needs the
// animated joint palette and the world transform supplied by the client.
[[nodiscard]] SkinnedModel make_blockout_player_model();

} // namespace ose::maps
