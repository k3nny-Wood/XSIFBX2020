// Softimage's side of characters: chains and neutral poses, envelopes and shape keys.
#pragma once
#include <xsi_x3dobject.h>
#include <xsi_ref.h>
#include <string>
#include <vector>
#include "scene.h"

// While one of these lives the object's envelopes are muted: its geometry is then the shape that was bound.
class EnvelopeOff {
public:
    explicit EnvelopeOff(const XSI::X3DObject& object);
    ~EnvelopeOff();

private:
    XSI::CRefArray muted_;
};

// Whether the mesh has an envelope or shape keys.
bool HasDeformers(const XSI::X3DObject& object);

// Chain elements and objects with a neutral pose: their local transform is taken from the world transforms.
void ReadFromWorld(const XSI::X3DObject& object, const xf::Scene& scene, xf::Node& node, bool animation);

// The mesh's envelope (bound pose and weights) and shape keys; `objects` holds one object per node of the scene.
void ReadDeformers(const XSI::X3DObject& object, const std::vector<XSI::X3DObject>& objects, const std::vector<int>& context, int own, xf::Scene& scene, xf::Mesh& mesh, bool animation,
                   std::vector<std::wstring>& notes);

// Shapes and envelope onto a built mesh object; `created` holds one object per node.
void BuildDeformers(const xf::Scene& scene, const xf::Node& node, const xf::Mesh& mesh, std::vector<XSI::X3DObject>& created, XSI::X3DObject& object,
                    std::vector<std::wstring>& notes);
