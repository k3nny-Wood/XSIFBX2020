// Picture files lying beside an imported file, named as Quixel Megascans names them
// (<asset>_<resolution>_<Map>[_LODn].<type>): a file from such a library carries no textures of its own.
#pragma once
#include <string>
#include <vector>
#include "scene.h"

namespace xf {

// Gives every material without pictures the ones found in the file's folder (or, for a variant folder, the one above).
// A scene with no materials gets one, put on every mesh. Nothing is changed when no pictures of this asset are there.
void AddTexturesBeside(const std::wstring& file, Scene& scene, std::vector<std::wstring>& notes);

}  // namespace xf
