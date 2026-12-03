// The file's side: an xf::Scene written to and read from FBX with Autodesk's FBX SDK.
#pragma once
#include <string>
#include <vector>
#include "scene.h"

namespace xf {

struct ExportOptions {
    bool ascii = false;
    bool embedTextures = false;   // the picture files travel inside the FBX file
};

struct ImportOptions {
    bool materials = true;
    bool findTextures = true;     // materials without pictures get the ones lying beside the file (Megascans naming)
    bool animation = true;
    bool instances = true;        // objects sharing a mesh stay shared; off: every one gets a copy of its own
    double centimetresPerUnit = 10.0;   // what one Softimage unit is in the scene being made
};

// Files are written Y up, in centimetres, in the FBX 2020 binary (or text) layout.
bool ExportFbx(const std::wstring& path, const Scene& scene, const ExportOptions& options, std::vector<std::wstring>& notes, std::wstring& error);

// Any version the SDK reads. The result is Y up and in the units of scene.centimetresPerUnit, whatever the file uses.
bool ImportFbx(const std::wstring& path, Scene& scene, const ImportOptions& options, std::vector<std::wstring>& notes, std::wstring& error);

}  // namespace xf
