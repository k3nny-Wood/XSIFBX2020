#include "xsi_extras.h"
#include <xsi_application.h>
#include <xsi_constraint.h>
#include <xsi_fcurve.h>
#include <xsi_kinematics.h>
#include <xsi_kinematicstate.h>
#include <xsi_light.h>
#include <xsi_parameter.h>
#include <xsi_primitive.h>
#include <xsi_shader.h>
#include <xsi_time.h>
#include <algorithm>
#include <cmath>

using namespace XSI;

namespace {

const wchar_t* const kChannels[9] = {L"posx", L"posy", L"posz", L"rotx", L"roty", L"rotz", L"sclx", L"scly", L"sclz"};
constexpr double kPi = 3.14159265358979323846;

CValue Setting(const wchar_t* path) {
    CValueArray arguments;
    arguments.Add(CValue(CString(path)));
    CValue result;
    Application().ExecuteCommand(L"GetValue", arguments, result);
    return result;
}

void Set(const wchar_t* path, double value) {
    CValueArray arguments;
    arguments.Add(CValue(CString(path)));
    arguments.Add(CValue(value));
    CValue unused;
    Application().ExecuteCommand(L"SetValue", arguments, unused);
}

double Of(const Primitive& primitive, const wchar_t* name, double otherwise) {
    const CValue v = primitive.GetParameterValue(name);
    return v.IsEmpty() ? otherwise : double(v);
}

// The light's colour and strength live on its shader.
Shader LightShader(const X3DObject& object) {
    CRef reference;
    reference.Set(object.GetFullName());
    const Light light(reference);
    if (!light.IsValid()) return Shader();
    const CRefArray shaders = light.GetShaders();
    return shaders.GetCount() ? Shader(shaders[0]) : Shader();
}

Parameter Of(const Shader& shader, const wchar_t* name) { return shader.IsValid() ? Parameter(shader.GetParameters().GetItem(name)) : Parameter(); }

// One value per frame of a parameter; empty when it does not change.
std::vector<double> Sample(const Parameter& parameter, const xf::Scene& scene) {
    std::vector<double> values;
    if (!parameter.IsValid() || !parameter.IsAnimated()) return values;
    for (int f = scene.firstFrame; f <= scene.lastFrame; ++f) values.push_back(double(parameter.GetValue(double(f))));
    if (!xf::Varies(values, 1)) values.clear();
    return values;
}

double VerticalToHorizontal(double degrees, double aspect) { return 2.0 * std::atan(std::tan(degrees * kPi / 360.0) * aspect) * 180.0 / kPi; }

bool Curve(Parameter parameter, const xf::Scene& scene, const std::vector<double>& values, size_t first, size_t width) {
    if (!parameter.IsValid()) return false;
    FCurve curve;
    if (parameter.AddFCurve(siStandardFCurve, curve) != CStatus::OK) return false;
    CTimeArray times;
    CValueArray keys;
    const int frames = int(values.size() / width);
    for (int f = 0; f < frames; ++f) {
        times.Add(CTime(double(scene.firstFrame + f)));
        keys.Add(CValue(values[f * width + first]));
    }
    return curve.SetKeys(times, keys) == CStatus::OK;
}

}  // namespace

void ReadTimeline(xf::Scene& scene) {
    const CValue first = Setting(L"PlayControl.In"), last = Setting(L"PlayControl.Out"), rate = Setting(L"PlayControl.Rate");
    if (!first.IsEmpty()) scene.firstFrame = int(std::floor(double(first) + 0.5));
    if (!last.IsEmpty()) scene.lastFrame = int(std::floor(double(last) + 0.5));
    if (!rate.IsEmpty() && double(rate) > 0) scene.frameRate = double(rate);
    if (scene.lastFrame < scene.firstFrame) scene.lastFrame = scene.firstFrame;
}

void WriteTimeline(const xf::Scene& scene) {
    Set(L"PlayControl.Rate", scene.frameRate);
    Set(L"PlayControl.Out", scene.lastFrame);   // first the end, so that the start is never past it
    Set(L"PlayControl.In", scene.firstFrame);
    Set(L"PlayControl.Out", scene.lastFrame);
    Set(L"PlayControl.GlobalIn", scene.firstFrame);
    Set(L"PlayControl.GlobalOut", scene.lastFrame);
}

void ReadCameraObject(const X3DObject& object, xf::Scene& scene, xf::Node& node) {
    const Primitive p = object.GetActivePrimitive();
    xf::Camera camera;
    camera.orthographic = Of(p, L"proj", 1) == 0;
    camera.aspect = Of(p, L"aspect", camera.aspect);
    camera.fieldOfView = Of(p, L"fov", camera.fieldOfView);
    const bool vertical = Of(p, L"fovtype", 1) == 0;
    if (vertical) camera.fieldOfView = VerticalToHorizontal(camera.fieldOfView, camera.aspect);
    camera.nearPlane = Of(p, L"near", camera.nearPlane);
    camera.farPlane = Of(p, L"far", camera.farPlane);
    camera.orthoHeight = Of(p, L"orthoheight", camera.orthoHeight);
    node.camera = int(scene.cameras.size());
    scene.cameras.push_back(camera);
}

void ReadLightObject(const X3DObject& object, xf::Scene& scene, xf::Node& node) {
    const Primitive p = object.GetActivePrimitive();
    xf::Light light;
    const long type = long(Of(p, L"Type", 0));
    light.type = type == 1 ? xf::LightType::Directional : type == 2 ? xf::LightType::Spot : xf::LightType::Point;
    if (bool(p.GetParameterValue(L"LightArea"))) light.type = xf::LightType::Area;
    light.cone = Of(p, L"LightCone", light.cone);
    const Shader shader = LightShader(object);
    const Parameter colour = Of(shader, L"color");
    if (colour.IsValid()) {
        const wchar_t* const names[3] = {L"red", L"green", L"blue"};
        for (int i = 0; i < 3; ++i) {
            const Parameter channel(colour.GetParameters().GetItem(names[i]));
            if (channel.IsValid()) light.colour[i] = float(double(channel.GetValue()));
        }
    }
    const Parameter strength = Of(shader, L"intensity");
    if (strength.IsValid()) light.intensity = double(strength.GetValue());
    node.light = int(scene.lights.size());
    scene.lights.push_back(light);
}

void SampleObject(const X3DObject& object, const xf::Scene& scene, xf::Node& node) {
    if (scene.Frames() < 2) return;
    const KinematicState local = object.GetKinematics().GetLocal();
    Parameter parameters[9];
    // chains are posed by their solver and constrained objects by their constraints: neither shows as animation on itself
    const CString type = object.GetType();
    bool moves = type == L"root" || type == L"bone" || type == L"eff" || object.GetKinematics().GetConstraints().GetCount() > 0;
    for (int i = 0; i < 9; ++i) {
        parameters[i] = Parameter(local.GetParameters().GetItem(kChannels[i]));
        moves = moves || (parameters[i].IsValid() && parameters[i].IsAnimated());
    }
    if (moves) {
        node.track.resize(size_t(scene.Frames()) * 9);
        for (int i = 0; i < 9; ++i)
            for (int f = 0; f < scene.Frames(); ++f)
                node.track[size_t(f) * 9 + i] = parameters[i].IsValid() ? double(parameters[i].GetValue(double(scene.firstFrame + f))) : 0.0;
        xf::Unroll(node.track);
        if (!xf::Varies(node.track, 9)) node.track.clear();
    }
    if (node.camera >= 0) {
        const Primitive p = object.GetActivePrimitive();
        node.fieldOfView = Sample(Parameter(p.GetParameters().GetItem(L"fov")), scene);
        if (Of(p, L"fovtype", 1) == 0)
            for (double& v : node.fieldOfView) v = VerticalToHorizontal(v, Of(p, L"aspect", 4.0 / 3.0));
    }
    if (node.light >= 0) node.intensity = Sample(Of(LightShader(object), L"intensity"), scene);
}

bool MakeCamera(const xf::Camera& camera, const CString& name, X3DObject& parent, X3DObject& object) {
    if (parent.AddPrimitive(L"Camera", name, object) != CStatus::OK) return false;
    Primitive p = object.GetActivePrimitive();
    p.PutParameterValue(L"proj", CValue(LONG(camera.orthographic ? 0 : 1)));
    p.PutParameterValue(L"fovtype", CValue(LONG(1)));
    p.PutParameterValue(L"aspect", camera.aspect);
    p.PutParameterValue(L"fov", camera.fieldOfView);
    p.PutParameterValue(L"near", camera.nearPlane);
    p.PutParameterValue(L"far", camera.farPlane);
    if (camera.orthographic) p.PutParameterValue(L"orthoheight", camera.orthoHeight);
    return true;
}

bool MakeLight(const xf::Light& light, const CString& name, X3DObject& parent, X3DObject& object) {
    const wchar_t* preset = light.type == xf::LightType::Directional ? L"Infinite" : light.type == xf::LightType::Spot ? L"Spot" : L"Point";
    Light made;
    if (parent.AddLight(preset, false, name, made) != CStatus::OK) return false;
    object = made;
    Primitive p = object.GetActivePrimitive();
    if (light.type == xf::LightType::Spot) p.PutParameterValue(L"LightCone", light.cone);
    if (light.type == xf::LightType::Area) p.PutParameterValue(L"LightArea", true);
    const Shader shader = LightShader(object);
    const Parameter colour = Of(shader, L"color");
    if (colour.IsValid()) {
        const wchar_t* const names[3] = {L"red", L"green", L"blue"};
        for (int i = 0; i < 3; ++i) {
            Parameter channel(colour.GetParameters().GetItem(names[i]));
            if (channel.IsValid()) channel.PutValue(double(light.colour[i]));
        }
    }
    Parameter strength = Of(shader, L"intensity");
    if (strength.IsValid()) strength.PutValue(light.intensity);
    return true;
}

void WriteAnimationOf(const xf::Node& node, const xf::Scene& scene, X3DObject& object, std::vector<std::wstring>& notes) {
    bool all = true;
    if (!node.track.empty()) {
        const KinematicState local = object.GetKinematics().GetLocal();
        for (int i = 0; i < 9; ++i) {
            std::vector<double> one;
            for (size_t f = 0; f < node.track.size() / 9; ++f) one.push_back(node.track[f * 9 + i]);
            // a channel that stays put keeps its value without a curve
            if (xf::Varies(one, 1)) all = Curve(Parameter(local.GetParameters().GetItem(kChannels[i])), scene, one, 0, 1) && all;
            else if (!one.empty()) Parameter(local.GetParameters().GetItem(kChannels[i])).PutValue(one[0]);
        }
    }
    if (!node.fieldOfView.empty() && node.camera >= 0) all = Curve(Parameter(object.GetActivePrimitive().GetParameters().GetItem(L"fov")), scene, node.fieldOfView, 0, 1) && all;
    if (!node.intensity.empty() && node.light >= 0) all = Curve(Of(LightShader(object), L"intensity"), scene, node.intensity, 0, 1) && all;
    if (!all) notes.push_back(node.name + L": some of its animation could not be set");
}
