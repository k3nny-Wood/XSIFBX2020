// An xf::Scene written as glTF 2.0: a .glb (one file) or a .gltf with a .bin and picture files beside it. Nothing here depends on
// Softimage or the FBX SDK.
#pragma once
#include <string>
#include <vector>
#include "scene.h"

namespace xf {

struct GltfExportOptions {
    bool binary = true;     // .glb: the data and pictures inside the file
    bool animation = true;
};

// Y up, metres. Meshes become triangles with one vertex per distinct combination of place, normal, UVs and colour, and one primitive
// per material. Materials follow glTF's metallic-roughness model; separate roughness, metallic and occlusion pictures are packed into
// the one picture glTF has for them, an opacity picture into the alpha of the colour picture. Skins, shape keys, the animation of
// nodes and of shape weights, cameras and punctual lights are written too.
bool ExportGltf(const std::wstring& path, const Scene& scene, const GltfExportOptions& options, std::vector<std::wstring>& notes, std::wstring& error);

}  // namespace xf
