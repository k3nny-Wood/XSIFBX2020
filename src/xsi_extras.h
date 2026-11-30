// Softimage's cameras, lights and animation, read into the exchange form and built from it.
#pragma once
#include <xsi_x3dobject.h>
#include <string>
#include <vector>
#include "scene.h"

void ReadTimeline(xf::Scene& scene);          // the playback range and frame rate
void WriteTimeline(const xf::Scene& scene);

void ReadCameraObject(const XSI::X3DObject& object, xf::Scene& scene, xf::Node& node);
void ReadLightObject(const XSI::X3DObject& object, xf::Scene& scene, xf::Node& node);
// Fills the node's tracks with what changes over the scene's frames, however it is driven (curves, constraints, rigs).
void SampleObject(const XSI::X3DObject& object, const xf::Scene& scene, xf::Node& node);

bool MakeCamera(const xf::Camera& camera, const XSI::CString& name, XSI::X3DObject& parent, XSI::X3DObject& object);
bool MakeLight(const xf::Light& light, const XSI::CString& name, XSI::X3DObject& parent, XSI::X3DObject& object);
// Puts the node's tracks on the object as animation curves, a key on every frame.
void WriteAnimationOf(const xf::Node& node, const xf::Scene& scene, XSI::X3DObject& object, std::vector<std::wstring>& notes);
