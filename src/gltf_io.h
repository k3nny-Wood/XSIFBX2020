// glTF 2.0 (.gltf with its files, and .glb) read into an xf::Scene. Nothing here depends on Softimage or the FBX SDK.
#pragma once
#include <string>
#include <vector>
#include "fbx_io.h"
#include "scene.h"

namespace xf {

// Y up, metres in the file; the result is in the units of scene.centimetresPerUnit. Pictures held inside the file are
// written to a folder beside it (<file>_textures), as Softimage needs files. Meshes, hierarchy, materials with their
// pictures, cameras and punctual lights are read; skins, morph targets and animation are not yet (noted).
bool ImportGltf(const std::wstring& path, Scene& scene, const ImportOptions& options, std::vector<std::wstring>& notes, std::wstring& error);

}  // namespace xf
