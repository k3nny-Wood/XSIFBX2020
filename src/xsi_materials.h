// Softimage materials read into the exchange form, and built from it: Cycles Principled BSDF when the Sycles add-on is
// there, otherwise Phong.
#pragma once
#include <xsi_ref.h>
#include <xsi_x3dobject.h>
#include <map>
#include <string>
#include <vector>
#include "scene.h"

class MaterialReader {
public:
    // The index of the material in scene.materials, added when new. -1: the scene's default material.
    int Add(const XSI::CRef& material, xf::Scene& scene);

private:
    std::map<std::wstring, int> known_;
};

class MaterialBuilder {
public:
    // type: 0 Cycles Principled BSDF, 1 always Softimage's own Phong material, 3 the Vulkan PBR node of XsiVulkanViewport.
    explicit MaterialBuilder(const xf::Scene& scene, int type = 0) : scene_(scene), phong_(type == 1), vulkan_(type == 3), made_(scene.materials.size()) {}
    // Puts the node's materials on the object: the first on the object, the others on polygon clusters.
    void Assign(XSI::X3DObject& object, const xf::Node& node, const xf::Mesh& mesh, std::vector<std::wstring>& notes);

private:
    std::wstring Make(int index, std::vector<std::wstring>& notes);   // the material's full name; empty: it failed
    const xf::Scene& scene_;
    bool phong_, vulkan_;
    std::vector<std::wstring> made_;
};
