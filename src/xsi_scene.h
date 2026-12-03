// Softimage's side: objects read into an xf::Scene, and an xf::Scene built into the open Softimage scene.
#pragma once
#include <xsi_ref.h>
#include <xsi_x3dobject.h>
#include <string>
#include <vector>
#include "scene.h"

// The given objects and everything below them. Meshes are read as they are shown (deformed), without subdivision.
// Anything that is neither a mesh nor a null becomes a plain node and is named in `notes`.
// With `animation`, whatever moves over the timeline's range is sampled at every frame.
void ReadScene(const std::vector<XSI::X3DObject>& roots, xf::Scene& scene, std::vector<std::wstring>& notes, bool animation = true);

// Builds the nodes under `parent`; `created` gets one object per node. Softimage renames what clashes.
bool BuildScene(const xf::Scene& scene, XSI::X3DObject parent, std::vector<XSI::X3DObject>& created, std::vector<std::wstring>& notes, bool phongMaterials = false);
