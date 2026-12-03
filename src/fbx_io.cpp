#include "fbx_io.h"
#include "textures.h"
#include <windows.h>
#include <fbxsdk.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <unordered_map>
#include <tuple>

namespace xf {
namespace {

// Softimage's creases run from 0 to 10, a file's from 0 to 1
constexpr double kFullCrease = 10.0;

// on a node whose normals are only what its hard edges give: an import then leaves them to the program
const char* const kComputedNormals = "XsiFbxComputedNormals";
// Softimage's model instances: the model's number, the instance's note of it, and the mark on the copies it lists
const char* const kModel = "XsiFbxModel";
const char* const kInstanceOf = "XsiFbxInstanceOf";
const char* const kInstanced = "XsiFbxInstanced";

std::string Utf8(const std::wstring& s) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(n), '\0');
    if (n) WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), &out[0], n, nullptr, nullptr);
    return out;
}

std::wstring Wide(const char* s) {
    const int n = s ? MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0) : 0;
    if (n <= 1) return std::wstring();
    std::wstring out(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &out[0], n);
    out.resize(size_t(n - 1));
    return out;
}

struct Destroy { void operator()(FbxManager* m) const { if (m) m->Destroy(); } };
using Manager = std::unique_ptr<FbxManager, Destroy>;

Manager NewManager() {
    Manager manager(FbxManager::Create());
    if (manager) manager->SetIOSettings(FbxIOSettings::Create(manager.get(), IOSROOT));
    return manager;
}

// Softimage's numbering of the orders, as the SDK's
const EFbxRotationOrder kOrders[6] = {eEulerXYZ, eEulerXZY, eEulerYXZ, eEulerYZX, eEulerZXY, eEulerZYX};

// A mesh's edges found by the vertices they join. (The SDK's own lookup per polygon takes time that grows with the
// square of the mesh.)
class Edges {
public:
    explicit Edges(FbxMesh* mesh) {
        const int count = mesh->GetMeshEdgeCount();
        if (!count) return;
        known_.reserve(size_t(count));
        mesh->BeginGetMeshEdgeVertices();
        for (int e = 0; e < count; ++e) {
            int a = -1, b = -1;
            mesh->GetMeshEdgeVertices(e, a, b);
            known_.emplace(Key(a, b), e);
        }
        mesh->EndGetMeshEdgeVertices();
    }
    bool Any() const { return !known_.empty(); }
    int Between(int a, int b) const {
        const auto at = known_.find(Key(a, b));
        return at == known_.end() ? -1 : at->second;
    }

private:
    static uint64_t Key(int a, int b) { return (uint64_t(uint32_t((std::min)(a, b))) << 32) | uint32_t((std::max)(a, b)); }
    std::unordered_map<uint64_t, int> known_;
};

// ---- writing ----

FbxMesh* WriteMesh(FbxScene* scene, const Mesh& in, const char* name, double scale) {
    FbxMesh* mesh = FbxMesh::Create(scene, name);
    const int vertices = int(in.positions.size() / 3);
    mesh->InitControlPoints(vertices);
    for (int v = 0; v < vertices; ++v)
        mesh->SetControlPointAt(FbxVector4(in.positions[v * 3] * scale, in.positions[v * 3 + 1] * scale, in.positions[v * 3 + 2] * scale), v);
    const size_t corners = in.cornerVertices.size();
    size_t c = 0;
    for (int size : in.polygonSizes) {
        mesh->BeginPolygon(-1, -1, -1, false);
        for (int k = 0; k < size && c < corners; ++k, ++c) mesh->AddPolygon(in.cornerVertices[c]);
        mesh->EndPolygon();
    }

    if (in.normals.size() == corners * 3) {
        FbxGeometryElementNormal* normals = mesh->CreateElementNormal();
        normals->SetMappingMode(FbxGeometryElement::eByPolygonVertex);
        normals->SetReferenceMode(FbxGeometryElement::eDirect);
        for (size_t i = 0; i < corners; ++i) normals->GetDirectArray().Add(FbxVector4(in.normals[i * 3], in.normals[i * 3 + 1], in.normals[i * 3 + 2]));
    }

    // hard edges and creases are per edge in the file
    mesh->BuildMeshEdgeArray();
    const int edges = mesh->GetMeshEdgeCount();
    std::vector<int> smooth(size_t(edges), 1);
    std::vector<double> crease(size_t(edges), 0.0);
    bool creased = false;
    c = 0;
    const Edges found(mesh);
    for (int p = 0; p < int(in.polygonSizes.size()); ++p)
        for (int k = 0; k < in.polygonSizes[p]; ++k, ++c) {
            const size_t next = c - size_t(k) + size_t((k + 1) % in.polygonSizes[p]);
            const int e = c < corners && next < corners ? found.Between(in.cornerVertices[c], in.cornerVertices[next]) : -1;
            if (e < 0 || e >= edges || c >= corners) continue;
            if (c < in.hard.size() && in.hard[c]) smooth[e] = 0;
            if (c < in.creases.size() && in.creases[c] != 0.0f) { crease[e] = (std::min)(in.creases[c] / kFullCrease, 1.0); creased = true; }
        }
    FbxGeometryElementSmoothing* smoothing = mesh->CreateElementSmoothing();
    smoothing->SetMappingMode(FbxGeometryElement::eByEdge);
    smoothing->SetReferenceMode(FbxGeometryElement::eDirect);
    for (int s : smooth) smoothing->GetDirectArray().Add(s);
    if (creased) {
        FbxGeometryElementCrease* element = mesh->CreateElementEdgeCrease();
        element->SetMappingMode(FbxGeometryElement::eByEdge);
        element->SetReferenceMode(FbxGeometryElement::eDirect);
        for (double v : crease) element->GetDirectArray().Add(v);
    }

    if (in.vertexCreases.size() == size_t(vertices)) {
        FbxGeometryElementCrease* element = mesh->CreateElementVertexCrease();
        element->SetMappingMode(FbxGeometryElement::eByControlPoint);
        element->SetReferenceMode(FbxGeometryElement::eDirect);
        for (double v : in.vertexCreases) element->GetDirectArray().Add((std::min)(v / kFullCrease, 1.0));
    }
    for (const Layer& layer : in.uvs) {
        if (layer.values.size() != corners * 3) continue;
        FbxGeometryElementUV* uv = mesh->CreateElementUV(Utf8(layer.name).c_str());
        uv->SetMappingMode(FbxGeometryElement::eByPolygonVertex);
        uv->SetReferenceMode(FbxGeometryElement::eIndexToDirect);
        // corners of one vertex with one value share an entry: that is what tells other programs the UV islands
        std::map<std::tuple<int, float, float>, int> known;
        for (size_t i = 0; i < corners; ++i) {
            const auto key = std::make_tuple(in.cornerVertices[i], layer.values[i * 3], layer.values[i * 3 + 1]);
            auto at = known.find(key);
            if (at == known.end()) at = known.emplace(key, uv->GetDirectArray().Add(FbxVector2(layer.values[i * 3], layer.values[i * 3 + 1]))).first;
            uv->GetIndexArray().Add(at->second);
        }
    }
    for (const Layer& layer : in.colours) {
        if (layer.values.size() != corners * 4) continue;
        FbxGeometryElementVertexColor* colour = mesh->CreateElementVertexColor();
        colour->SetName(Utf8(layer.name).c_str());
        colour->SetMappingMode(FbxGeometryElement::eByPolygonVertex);
        colour->SetReferenceMode(FbxGeometryElement::eDirect);
        for (size_t i = 0; i < corners; ++i)
            colour->GetDirectArray().Add(FbxColor(layer.values[i * 4], layer.values[i * 4 + 1], layer.values[i * 4 + 2], layer.values[i * 4 + 3]));
    }
    return mesh;
}

// ---- cameras, lights, animation ----

// A file's camera looks along +X and its lights along -Y; Softimage's look along -Z. This turn, applied after the node's
// own rotation, makes the file's thing look where Softimage's does.
FbxVector4 CameraTurn() { return FbxVector4(0, 90, 0); }
FbxVector4 LightTurn() { return FbxVector4(90, 0, 0); }
FbxAMatrix Turn(const FbxVector4& angles) { FbxAMatrix m; m.SetR(angles); return m; }
FbxVector4 TurnOf(const Node& n) { return n.camera >= 0 ? CameraTurn() : n.light >= 0 ? LightTurn() : FbxVector4(0, 0, 0); }
bool Turned(const FbxVector4& v) { return v[0] != 0 || v[1] != 0 || v[2] != 0; }

constexpr double kFilmWidth = 36.0 / 25.4;   // inches: a 36 mm film back
constexpr double kIntensity = 100.0;         // a file's intensity for Softimage's 1

FbxCamera* WriteCamera(FbxScene* scene, const Camera& in, const char* name, double scale) {
    FbxCamera* camera = FbxCamera::Create(scene, name);
    camera->ProjectionType.Set(in.orthographic ? FbxCamera::eOrthogonal : FbxCamera::ePerspective);
    camera->SetAspect(FbxCamera::eFixedRatio, in.aspect, 1.0);
    camera->SetApertureWidth(kFilmWidth);
    camera->SetApertureHeight(kFilmWidth / in.aspect);
    camera->FilmAspectRatio.Set(in.aspect);
    camera->SetApertureMode(FbxCamera::eHorizontal);
    camera->FieldOfView.Set(in.fieldOfView);
    camera->FocalLength.Set(camera->ComputeFocalLength(in.fieldOfView));
    camera->NearPlane.Set(in.nearPlane * scale);
    camera->FarPlane.Set(in.farPlane * scale);
    camera->OrthoZoom.Set(1.0);
    FbxProperty height = FbxProperty::Create(camera, FbxDoubleDT, "XsiFbxOrthoHeight");
    height.ModifyFlag(FbxPropertyFlags::eUserDefined, true);
    height.Set(FbxDouble(in.orthoHeight * scale));
    return camera;
}

FbxLight* WriteLight(FbxScene* scene, const Light& in, const char* name) {
    FbxLight* light = FbxLight::Create(scene, name);
    const FbxLight::EType types[4] = {FbxLight::ePoint, FbxLight::eDirectional, FbxLight::eSpot, FbxLight::eArea};
    light->LightType.Set(types[int(in.type)]);
    light->Color.Set(FbxDouble3(in.colour[0], in.colour[1], in.colour[2]));
    light->Intensity.Set(in.intensity * kIntensity);
    light->OuterAngle.Set(in.cone);
    light->InnerAngle.Set(in.cone);
    return light;
}

// Keys one value per frame onto a curve of `property` (`channel`: null for a plain number).
void Keys(FbxProperty property, FbxAnimLayer* layer, const char* channel, const Scene& in, const std::vector<double>& values, size_t first, size_t width, double factor) {
    FbxAnimCurveNode* node = property.GetCurveNode(layer, true);
    if (!node) return;
    FbxAnimCurve* curve = channel ? property.GetCurve(layer, channel, true) : property.GetCurve(layer, true);
    if (!curve) return;
    curve->KeyModifyBegin();
    const int frames = int(values.size() / width);
    for (int f = 0; f < frames; ++f) {
        FbxTime time;
        time.SetSecondDouble((in.firstFrame + f) / in.frameRate);
        const int key = curve->KeyAdd(time);
        curve->KeySet(key, time, float(values[f * width + first] * factor), FbxAnimCurveDef::eInterpolationLinear);
    }
    curve->KeyModifyEnd();
}

void WriteAnimation(FbxScene* scene, const Scene& in, const std::vector<FbxNode*>& nodes, double scale) {
    FbxAnimStack* stack = FbxAnimStack::Create(scene, "Take 001");
    FbxAnimLayer* layer = FbxAnimLayer::Create(scene, "Layer");
    stack->AddMember(layer);
    scene->GetGlobalSettings().SetTimeMode(FbxTime::ConvertFrameRateToTimeMode(in.frameRate));
    if (FbxTime::ConvertFrameRateToTimeMode(in.frameRate) == FbxTime::eDefaultMode) {
        scene->GetGlobalSettings().SetTimeMode(FbxTime::eCustom);
        scene->GetGlobalSettings().SetCustomFrameRate(in.frameRate);
    }
    FbxTime start, stop;
    start.SetSecondDouble(in.firstFrame / in.frameRate);
    stop.SetSecondDouble(in.lastFrame / in.frameRate);
    stack->SetLocalTimeSpan(FbxTimeSpan(start, stop));
    scene->GetGlobalSettings().SetTimelineDefaultTimeSpan(FbxTimeSpan(start, stop));
    const char* const channels[3] = {FBXSDK_CURVENODE_COMPONENT_X, FBXSDK_CURVENODE_COMPONENT_Y, FBXSDK_CURVENODE_COMPONENT_Z};
    for (size_t i = 0; i < in.nodes.size(); ++i) {
        const Node& n = in.nodes[i];
        FbxNode* node = nodes[i];
        if (!n.track.empty()) {
            std::vector<double> track = n.track;
            if (n.parent >= 0 && Turned(TurnOf(in.nodes[size_t(n.parent)]))) {   // under a camera or light: positions turn back too
                const FbxAMatrix back = Turn(TurnOf(in.nodes[size_t(n.parent)])).Inverse();
                for (size_t f = 0; f + 8 < track.size(); f += 9) {
                    const FbxVector4 t = back.MultT(FbxVector4(track[f], track[f + 1], track[f + 2]));
                    for (int k = 0; k < 3; ++k) track[f + k] = t[k];
                }
            }
            for (int k = 0; k < 3; ++k) {
                Keys(node->LclTranslation, layer, channels[k], in, track, size_t(k), 9, scale);
                Keys(node->LclRotation, layer, channels[k], in, track, size_t(3 + k), 9, 1.0);
                Keys(node->LclScaling, layer, channels[k], in, track, size_t(6 + k), 9, 1.0);
            }
        }
        if (!n.fieldOfView.empty())
            if (FbxCamera* camera = node->GetCamera()) {
                camera->FieldOfView.ModifyFlag(FbxPropertyFlags::eAnimatable, true);
                Keys(camera->FieldOfView, layer, nullptr, in, n.fieldOfView, 0, 1, 1.0);
                std::vector<double> focal;
                for (double v : n.fieldOfView) focal.push_back(camera->ComputeFocalLength(v));
                camera->FocalLength.ModifyFlag(FbxPropertyFlags::eAnimatable, true);
                Keys(camera->FocalLength, layer, nullptr, in, focal, 0, 1, 1.0);
            }
        if (!n.intensity.empty())
            if (FbxLight* light = node->GetLight()) Keys(light->Intensity, layer, nullptr, in, n.intensity, 0, 1, kIntensity);
        if (n.mesh >= 0) {
            FbxMesh* mesh = node->GetMesh();
            const Mesh& m = in.meshes[size_t(n.mesh)];
            FbxBlendShape* blend = mesh && mesh->GetDeformerCount(FbxDeformer::eBlendShape) ? static_cast<FbxBlendShape*>(mesh->GetDeformer(0, FbxDeformer::eBlendShape)) : nullptr;
            for (size_t k = 0; blend && k < m.shapes.size() && int(k) < blend->GetBlendShapeChannelCount(); ++k)
                if (!m.shapes[k].track.empty()) Keys(blend->GetBlendShapeChannel(int(k))->DeformPercent, layer, nullptr, in, m.shapes[k].track, 0, 1, 100.0);
        }
    }
}

Camera ReadCamera(FbxCamera* in, double scale) {
    Camera out;
    out.orthographic = in->ProjectionType.Get() == FbxCamera::eOrthogonal;
    const double width = in->GetApertureWidth(), height = in->GetApertureHeight();
    if (in->GetAspectRatioMode() != FbxCamera::eWindowSize && in->AspectHeight.Get() > 0) out.aspect = in->AspectWidth.Get() / in->AspectHeight.Get();
    else if (height > 0) out.aspect = width / height;
    switch (in->GetApertureMode()) {
        case FbxCamera::eHorizontal: out.fieldOfView = in->FieldOfView.Get(); break;
        case FbxCamera::eVertical: out.fieldOfView = 2.0 * std::atan(std::tan(in->FieldOfView.Get() * FBXSDK_PI / 360.0) * out.aspect) * 180.0 / FBXSDK_PI; break;
        case FbxCamera::eHorizAndVert: out.fieldOfView = in->FieldOfViewX.Get(); break;
        default: out.fieldOfView = 2.0 * std::atan(width * 25.4 / (2.0 * in->FocalLength.Get())) * 180.0 / FBXSDK_PI; break;
    }
    out.nearPlane = in->NearPlane.Get() * scale;
    out.farPlane = in->FarPlane.Get() * scale;
    const FbxProperty ortho = in->FindProperty("XsiFbxOrthoHeight");
    if (ortho.IsValid()) out.orthoHeight = ortho.Get<FbxDouble>() * scale;
    return out;
}

Light ReadLight(FbxLight* in) {
    Light out;
    switch (in->LightType.Get()) {
        case FbxLight::eDirectional: out.type = LightType::Directional; break;
        case FbxLight::eSpot: out.type = LightType::Spot; break;
        case FbxLight::eArea: case FbxLight::eVolume: out.type = LightType::Area; break;
        default: out.type = LightType::Point;
    }
    const FbxDouble3 c = in->Color.Get();
    for (int i = 0; i < 3; ++i) out.colour[i] = float(c[i]);
    out.intensity = in->Intensity.Get() / kIntensity;
    out.cone = in->OuterAngle.Get();
    return out;
}

// ---- skin and shapes ----

FbxAMatrix ToFbx(const Matrix& in, double scale) {
    FbxAMatrix out;   // the SDK keeps a transform's translation in its fourth row
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) out[j][i] = i < 3 && j == 3 ? in.m[i][j] * scale : in.m[i][j];
    return out;
}

Matrix FromFbx(const FbxAMatrix& in, double scale) {
    Matrix out;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) out.m[i][j] = i < 3 && j == 3 ? in.Get(j, i) * scale : in.Get(j, i);
    return out;
}

// A transform in the file's units, with the lengths of its axes brought to the exchange form's units.
Matrix World(const FbxAMatrix& in, double scale) { return FromFbx(in, scale); }

void WriteDeformers(FbxScene* scene, const Mesh& in, FbxMesh* mesh, const std::vector<FbxNode*>& nodes, double scale, FbxPose* pose) {
    if (!in.bones.empty()) {
        FbxSkin* skin = FbxSkin::Create(scene, "skin");
        skin->SetSkinningType(FbxSkin::eLinear);
        // positions are written in the exchange form's units times `scale`, so a bind transform only moves its translation
        const FbxAMatrix meshBind = ToFbx(in.bind, scale);
        for (const Bone& bone : in.bones) {
            if (bone.node < 0 || size_t(bone.node) >= nodes.size()) continue;
            FbxCluster* cluster = FbxCluster::Create(scene, "cluster");
            cluster->SetLink(nodes[size_t(bone.node)]);
            cluster->SetLinkMode(FbxCluster::eNormalize);
            for (size_t v = 0; v < bone.vertices.size(); ++v) cluster->AddControlPointIndex(bone.vertices[v], bone.weights[v]);
            cluster->SetTransformMatrix(meshBind);
            const FbxAMatrix at = ToFbx(bone.bind, scale);
            cluster->SetTransformLinkMatrix(at);
            skin->AddCluster(cluster);
            if (pose->Find(nodes[size_t(bone.node)]) < 0) pose->Add(nodes[size_t(bone.node)], FbxMatrix(at));
        }
        mesh->AddDeformer(skin);
        if (mesh->GetNode() && pose->Find(mesh->GetNode()) < 0) pose->Add(mesh->GetNode(), FbxMatrix(meshBind));
    }
    if (!in.shapes.empty()) {
        FbxBlendShape* blend = FbxBlendShape::Create(scene, "shapes");
        for (const Shape& s : in.shapes) {
            const std::string name = Utf8(s.name);
            FbxBlendShapeChannel* channel = FbxBlendShapeChannel::Create(scene, name.c_str());
            FbxShape* shape = FbxShape::Create(scene, name.c_str());
            const int count = mesh->GetControlPointsCount();
            shape->InitControlPoints(count);
            for (int v = 0; v < count; ++v) shape->SetControlPointAt(mesh->GetControlPointAt(v), v);
            for (size_t i = 0; i < s.vertices.size(); ++i) {
                const int v = s.vertices[i];
                if (v < 0 || v >= count) continue;
                FbxVector4 point = mesh->GetControlPointAt(v);
                for (int k = 0; k < 3; ++k) point[k] += s.offsets[i * 3 + k] * scale;
                shape->SetControlPointAt(point, v);
            }
            channel->AddTargetShape(shape);
            channel->DeformPercent.Set(s.weight * 100.0);
            blend->AddBlendShapeChannel(channel);
        }
        mesh->AddDeformer(blend);
    }
}

void ReadShapes(FbxMesh* mesh, const FbxAMatrix& geometric, double scale, FbxAnimLayer* layer, const Scene& scene, Mesh& out) {
    const int count = mesh->GetControlPointsCount();
    for (int d = 0; d < mesh->GetDeformerCount(FbxDeformer::eBlendShape); ++d) {
        FbxBlendShape* blend = static_cast<FbxBlendShape*>(mesh->GetDeformer(d, FbxDeformer::eBlendShape));
        for (int c = 0; c < blend->GetBlendShapeChannelCount(); ++c) {
            FbxBlendShapeChannel* channel = blend->GetBlendShapeChannel(c);
            if (!channel->GetTargetShapeCount()) continue;
            FbxShape* shape = channel->GetTargetShape(channel->GetTargetShapeCount() - 1);   // (in-between shapes are left out)
            Shape s;
            s.name = Wide(channel->GetName());
            const size_t dot = s.name.find_last_of(L'.');
            if (dot != std::wstring::npos) s.name = s.name.substr(dot + 1);
            for (int v = 0; v < count && v < shape->GetControlPointsCount(); ++v) {
                const FbxVector4 a = geometric.MultT(mesh->GetControlPointAt(v)), b = geometric.MultT(shape->GetControlPointAt(v));
                const double x = (b[0] - a[0]) * scale, y = (b[1] - a[1]) * scale, z = (b[2] - a[2]) * scale;
                if (std::fabs(x) + std::fabs(y) + std::fabs(z) < 1e-7) continue;
                s.vertices.push_back(v);
                s.offsets.push_back(float(x)); s.offsets.push_back(float(y)); s.offsets.push_back(float(z));
            }
            s.weight = channel->DeformPercent.Get() / 100.0;
            if (layer && channel->DeformPercent.GetCurveNode(layer))
                for (int f = 0; f < scene.Frames(); ++f) {
                    FbxTime time;
                    time.SetSecondDouble((scene.firstFrame + f) / scene.frameRate);
                    s.track.push_back(double(channel->DeformPercent.EvaluateValue(time)) / 100.0);
                }
            out.shapes.push_back(std::move(s));
        }
    }
}

// The skin of a mesh; `index` gives each file node its place in the scene.
void ReadSkin(FbxMesh* mesh, const FbxAMatrix& geometric, double scale, const std::map<const FbxNode*, int>& index, Scene& scene, Mesh& out, const std::wstring& who, std::vector<std::wstring>& notes) {
    for (int d = 0; d < mesh->GetDeformerCount(FbxDeformer::eSkin); ++d) {
        FbxSkin* skin = static_cast<FbxSkin*>(mesh->GetDeformer(d, FbxDeformer::eSkin));
        for (int c = 0; c < skin->GetClusterCount(); ++c) {
            FbxCluster* cluster = skin->GetCluster(c);
            const auto at = index.find(cluster->GetLink());
            if (at == index.end()) continue;
            Bone bone;
            bone.node = at->second;
            const int* vertices = cluster->GetControlPointIndices();
            const double* weights = cluster->GetControlPointWeights();
            for (int i = 0; i < cluster->GetControlPointIndicesCount(); ++i)
                if (vertices[i] >= 0 && vertices[i] < mesh->GetControlPointsCount() && weights[i] > 0) { bone.vertices.push_back(vertices[i]); bone.weights.push_back(float(weights[i])); }
            FbxAMatrix meshBind, boneBind;
            cluster->GetTransformMatrix(meshBind);
            cluster->GetTransformLinkMatrix(boneBind);
            bone.bind = World(boneBind, scale);
            out.bind = World(meshBind, scale);
            scene.nodes[size_t(bone.node)].joint = true;
            out.bones.push_back(std::move(bone));
        }
        if (skin->GetSkinningType() == FbxSkin::eDualQuaternion) notes.push_back(who + L": its dual quaternion skinning comes in as Softimage's default blending");
    }
}

// ---- materials ----

// Where each map goes among a file's material properties (the first), and other names programs use for it.
const char* const kMapProperties[MapCount][5] = {
    {FbxSurfaceMaterial::sDiffuse, "Maya|baseColor", "Maya|base_color", "3dsMax|Parameters|base_color_map", "3dsMax|main|base_color_map"},
    {FbxSurfaceMaterial::sReflectionFactor, "Maya|metalness", "Maya|metallic", "3dsMax|Parameters|metalness_map", "3dsMax|main|metalness_map"},
    {FbxSurfaceMaterial::sShininess, "Maya|specularRoughness", "Maya|roughness", "3dsMax|Parameters|roughness_map", "3dsMax|main|roughness_map"},
    {"XsiFbxGlossinessMap"},
    {FbxSurfaceMaterial::sSpecular, FbxSurfaceMaterial::sSpecularFactor, "Maya|specularColor"},
    {FbxSurfaceMaterial::sNormalMap, "Maya|normalCamera", "3dsMax|Parameters|bump_map", "3dsMax|main|norm_map"},
    {FbxSurfaceMaterial::sBump},
    {FbxSurfaceMaterial::sDisplacementColor, "3dsMax|Parameters|displacement_map"},
    {FbxSurfaceMaterial::sTransparentColor, FbxSurfaceMaterial::sTransparencyFactor, "Maya|opacity", "3dsMax|Parameters|cutout_map"},
    {FbxSurfaceMaterial::sEmissive, "Maya|emissionColor", "3dsMax|Parameters|emit_color_map"},
    {FbxSurfaceMaterial::sAmbient, "Maya|ambientOcclusion", "3dsMax|main|ao_map"},
    {"XsiFbxTransmissionMap", "Maya|transmission", "3dsMax|Parameters|transparency_map"},
};
// the numbers a Phong surface cannot hold, kept as the program's own properties
const char* const kPbrValues[5] = {"XsiFbxMetallic", "XsiFbxRoughness", "XsiFbxSpecular", "XsiFbxTransmission", "XsiFbxIor"};

FbxSurfaceMaterial* WriteMaterial(FbxScene* scene, const Material& in) {
    FbxSurfacePhong* m = FbxSurfacePhong::Create(scene, Utf8(in.name).c_str());
    m->Diffuse.Set(FbxDouble3(in.colour[0], in.colour[1], in.colour[2]));
    m->DiffuseFactor.Set(1.0);
    m->Emissive.Set(FbxDouble3(in.emission[0], in.emission[1], in.emission[2]));
    m->EmissiveFactor.Set(1.0);
    m->AmbientFactor.Set(0.0);
    m->TransparentColor.Set(FbxDouble3(1, 1, 1));
    m->TransparencyFactor.Set(1.0 - in.opacity);
    m->Specular.Set(FbxDouble3(1, 1, 1));
    m->SpecularFactor.Set(in.specular * 0.5);
    // what Blender reads back as roughness and metalness
    m->Shininess.Set((1.0 - in.roughness) * (1.0 - in.roughness) * 100.0);
    m->ReflectionFactor.Set(in.metallic);
    const float values[5] = {in.metallic, in.roughness, in.specular, in.transmission, in.ior};
    for (int i = 0; i < 5; ++i) {
        FbxProperty p = FbxProperty::Create(m, FbxDoubleDT, kPbrValues[i]);
        p.ModifyFlag(FbxPropertyFlags::eUserDefined, true);
        p.Set(FbxDouble(values[i]));
    }
    for (int i = 0; i < MapCount; ++i) {
        if (in.maps[i].empty() || !kMapProperties[i][0]) continue;
        FbxProperty property = m->FindProperty(kMapProperties[i][0]);
        if (!property.IsValid()) {
            property = FbxProperty::Create(m, FbxDouble3DT, kMapProperties[i][0]);
            property.ModifyFlag(FbxPropertyFlags::eUserDefined, true);
        }
        FbxFileTexture* texture = FbxFileTexture::Create(scene, kMapNames[i]);
        texture->SetFileName(Utf8(in.maps[i]).c_str());
        texture->SetTextureUse(i == MapNormal ? FbxTexture::eBumpNormalMap : FbxTexture::eStandard);
        texture->SetMappingType(FbxTexture::eUV);
        texture->SetMaterialUse(FbxFileTexture::eModelMaterial);
        property.ConnectSrcObject(texture);
    }
    return m;
}

bool Exists(const std::wstring& path) {
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// A file by its name under `folder`, in the folders below it down to `depth` levels (case does not matter); `budget` bounds the directory entries looked at.
std::wstring FindByName(const std::wstring& folder, const std::wstring& name, int depth, int& budget) {
    if (budget <= 0 || name.empty()) return std::wstring();
    WIN32_FIND_DATAW entry;
    const HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE) return std::wstring();
    std::vector<std::wstring> below;
    std::wstring found;
    do {
        if (--budget < 0) break;
        const std::wstring entryName = entry.cFileName;
        if (entryName == L"." || entryName == L"..") continue;
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { below.push_back(entryName); continue; }
        if (_wcsicmp(entryName.c_str(), name.c_str()) == 0) { found = folder + L"\\" + entryName; break; }
    } while (FindNextFileW(find, &entry));
    FindClose(find);
    if (!found.empty() || depth <= 0) return found;
    for (const std::wstring& sub : below) {
        found = FindByName(folder + L"\\" + sub, name, depth - 1, budget);
        if (!found.empty()) break;
    }
    return found;
}

// The picture a texture names: where it says, where it lies relative to the file, or else found by its name (also with another picture extension)
// beside the file, in the folders below it (textures, the .fbm folder of embedded pictures ...) and one level up.
std::wstring PictureOf(const FbxFileTexture* texture, const std::wstring& folder) {
    auto native = [](std::wstring s) { for (wchar_t& c : s) if (c == L'/') c = L'\\'; return s; };
    const std::wstring full = native(Wide(texture->GetFileName())), relative = native(Wide(texture->GetRelativeFileName()));
    if (!full.empty() && Exists(full)) return full;
    if (!relative.empty() && Exists(folder + L"\\" + relative)) return folder + L"\\" + relative;
    const std::wstring any = full.empty() ? relative : full;
    const std::wstring name = any.substr(any.find_last_of(L"\\") + 1);
    for (const wchar_t* sub : {L"\\", L"\\textures\\", L"\\..\\"})
        if (!name.empty() && Exists(folder + sub + name)) return folder + sub + name;
    if (!name.empty()) {
        const size_t dot = name.find_last_of(L'.');
        const std::wstring stem = dot == std::wstring::npos ? name : name.substr(0, dot);
        std::vector<std::wstring> names{name};
        for (const wchar_t* extension : {L".png", L".jpg", L".jpeg", L".tga", L".tif", L".tiff", L".bmp", L".exr", L".dds"}) names.push_back(stem + extension);
        for (const std::wstring& candidate : names) {
            int budget = 4000;
            std::wstring hit = FindByName(folder, candidate, 3, budget);
            if (hit.empty()) { budget = 2000; hit = FindByName(folder + L"\\..", candidate, 1, budget); }
            if (!hit.empty()) return hit;
        }
    }
    return full;
}

Material ReadMaterial(FbxSurfaceMaterial* m, const std::wstring& folder) {
    Material out;
    out.name = Wide(m->GetName());
    auto colour = [&](const char* name, const char* factor, float into[3]) {
        const FbxProperty p = m->FindProperty(name);
        if (!p.IsValid()) return false;
        const FbxDouble3 c = p.Get<FbxDouble3>();
        const FbxProperty q = m->FindProperty(factor);
        const double f = q.IsValid() ? double(q.Get<FbxDouble>()) : 1.0;
        for (int i = 0; i < 3; ++i) into[i] = float(c[i] * f);
        return true;
    };
    auto number = [&](const char* name, float& into) {
        const FbxProperty p = m->FindPropertyHierarchical(name);
        if (!p.IsValid()) return false;
        into = float(p.Get<FbxDouble>());
        return true;
    };
    colour(FbxSurfaceMaterial::sDiffuse, FbxSurfaceMaterial::sDiffuseFactor, out.colour);
    colour(FbxSurfaceMaterial::sEmissive, FbxSurfaceMaterial::sEmissiveFactor, out.emission);
    float transparent[3] = {0, 0, 0};
    if (colour(FbxSurfaceMaterial::sTransparentColor, FbxSurfaceMaterial::sTransparencyFactor, transparent))
        out.opacity = (std::max)(0.0f, (std::min)(1.0f, 1.0f - (transparent[0] + transparent[1] + transparent[2]) / 3.0f));
    float shininess = 0.0f;
    if (number(FbxSurfaceMaterial::sShininess, shininess) && shininess > 0.0f) out.roughness = (std::max)(0.0f, 1.0f - std::sqrt((std::min)(shininess, 100.0f) / 100.0f));
    float* values[5] = {&out.metallic, &out.roughness, &out.specular, &out.transmission, &out.ior};
    for (int i = 0; i < 5; ++i) number(kPbrValues[i], *values[i]);
    number("Maya|metalness", out.metallic);
    number("Maya|specularRoughness", out.roughness);

    for (int i = 0; i < MapCount; ++i)
        for (const char* name : kMapProperties[i]) {
            if (!name || !out.maps[i].empty()) continue;
            const FbxProperty p = m->FindPropertyHierarchical(name);
            if (!p.IsValid()) continue;
            const FbxFileTexture* texture = p.GetSrcObject<FbxFileTexture>(0);
            if (!texture)
                if (const FbxLayeredTexture* layered = p.GetSrcObject<FbxLayeredTexture>(0)) texture = layered->GetSrcObject<FbxFileTexture>(0);
            if (texture) out.maps[i] = PictureOf(texture, folder);
        }
    return out;
}

// ---- reading ----

// The value a layer element gives to one corner, whichever way the file lays it out.
template <class T, class Element> bool ElementValue(const Element* element, int vertex, int corner, int polygon, int edge, T& out) {
    int i = 0;
    switch (element->GetMappingMode()) {
        case FbxGeometryElement::eByControlPoint: i = vertex; break;
        case FbxGeometryElement::eByPolygonVertex: i = corner; break;
        case FbxGeometryElement::eByPolygon: i = polygon; break;
        case FbxGeometryElement::eByEdge: i = edge; break;
        case FbxGeometryElement::eAllSame: i = 0; break;
        default: return false;
    }
    if (i < 0) return false;
    if (element->GetReferenceMode() != FbxGeometryElement::eDirect) {
        if (i >= element->GetIndexArray().GetCount()) return false;
        i = element->GetIndexArray().GetAt(i);
    }
    if (i < 0 || i >= element->GetDirectArray().GetCount()) return false;
    out = element->GetDirectArray().GetAt(i);
    return true;
}

bool ReadMesh(FbxMesh* mesh, const FbxAMatrix& geometric, double scale, bool computedNormals, const std::wstring& who, Mesh& out, std::vector<std::wstring>& notes) {
    const int vertices = mesh->GetControlPointsCount(), polygons = mesh->GetPolygonCount();
    if (vertices <= 0 || polygons <= 0) { notes.push_back(who + L": no polygons"); return false; }
    out.positions.resize(size_t(vertices) * 3);
    for (int v = 0; v < vertices; ++v) {
        const FbxVector4 p = geometric.MultT(mesh->GetControlPointAt(v));
        for (int k = 0; k < 3; ++k) out.positions[size_t(v) * 3 + k] = p[k] * scale;
    }
    FbxAMatrix direction = geometric;   // for normals: no movement, and the inverse transpose keeps them square to the surface
    direction.SetT(FbxVector4(0, 0, 0));
    direction = direction.Inverse().Transpose();

    const FbxGeometryElementNormal* normals = mesh->GetElementNormal(0);
    const FbxGeometryElementSmoothing* smoothing = mesh->GetElementSmoothing(0);
    const FbxGeometryElementCrease* creases = mesh->GetElementEdgeCrease(0);
    if ((smoothing && smoothing->GetMappingMode() == FbxGeometryElement::eByEdge) || creases) {
        if (mesh->GetMeshEdgeCount() == 0) mesh->BuildMeshEdgeArray();
    }
    const int uvCount = mesh->GetElementUVCount(), colourCount = mesh->GetElementVertexColorCount();
    out.uvs.resize(size_t(uvCount));
    for (int i = 0; i < uvCount; ++i) {
        out.uvs[i].name = Wide(mesh->GetElementUV(i)->GetName());
        if (out.uvs[i].name.empty()) out.uvs[i].name = L"UVSet" + std::to_wstring(i + 1);
    }
    out.colours.resize(size_t(colourCount));
    for (int i = 0; i < colourCount; ++i) {
        out.colours[i].name = Wide(mesh->GetElementVertexColor(i)->GetName());
        if (out.colours[i].name.empty()) out.colours[i].name = L"Colour" + std::to_wstring(i + 1);
    }

    // 3ds Max gives smoothing groups: an edge is hard where its two polygons share none
    const bool groups = smoothing && smoothing->GetMappingMode() == FbxGeometryElement::eByPolygon;
    std::map<std::pair<int, int>, std::vector<std::pair<size_t, int>>> shared;   // edge -> (corner, group of its polygon)

    int corner = 0, dropped = 0;
    const Edges found(mesh);
    for (int p = 0; p < polygons; ++p) {
        const int size = mesh->GetPolygonSize(p);
        bool usable = size >= 3;
        for (int k = 0; usable && k < size; ++k) { const int v = mesh->GetPolygonVertex(p, k); usable = v >= 0 && v < vertices; }
        if (!usable) { corner += size > 0 ? size : 0; ++dropped; continue; }
        out.polygonSizes.push_back(size);
        if (const FbxGeometryElementMaterial* element = mesh->GetElementMaterial(0)) {
            const int at = element->GetMappingMode() == FbxGeometryElement::eByPolygon ? p : 0;
            out.polygonMaterials.push_back(at < element->GetIndexArray().GetCount() ? element->GetIndexArray().GetAt(at) : 0);
        }
        for (int k = 0; k < size; ++k, ++corner) {
            const int v = mesh->GetPolygonVertex(p, k);
            const size_t at = out.cornerVertices.size();
            out.cornerVertices.push_back(v);
            const int edge = found.Any() ? found.Between(v, mesh->GetPolygonVertex(p, (k + 1) % size)) : -1;
            if (normals) {
                FbxVector4 n(0, 1, 0, 0);
                ElementValue(normals, v, corner, p, edge, n);
                n[3] = 0;
                n = direction.MultT(n);
                n[3] = 0;
                n.Normalize();
                for (int i = 0; i < 3; ++i) out.normals.push_back(float(n[i]));
            }
            unsigned char hard = 0;
            if (smoothing && !groups) {
                int smooth = 1;
                if (ElementValue(smoothing, v, corner, p, edge, smooth)) hard = smooth == 0;
            } else if (groups) {
                int group = 0;
                ElementValue(smoothing, v, corner, p, edge, group);
                const int w = mesh->GetPolygonVertex(p, (k + 1) % size);
                shared[{(v < w ? v : w), (v < w ? w : v)}].push_back({at, group});
            }
            out.hard.push_back(hard);
            double crease = 0.0;
            if (creases) ElementValue(creases, v, corner, p, edge, crease);
            out.creases.push_back(float(crease * kFullCrease));
            for (int i = 0; i < uvCount; ++i) {
                FbxVector2 uv(0, 0);
                ElementValue(mesh->GetElementUV(i), v, corner, p, edge, uv);
                out.uvs[i].values.push_back(float(uv[0]));
                out.uvs[i].values.push_back(float(uv[1]));
                out.uvs[i].values.push_back(0.0f);
            }
            for (int i = 0; i < colourCount; ++i) {
                FbxColor colour(1, 1, 1, 1);
                ElementValue(mesh->GetElementVertexColor(i), v, corner, p, edge, colour);
                out.colours[i].values.push_back(float(colour.mRed));
                out.colours[i].values.push_back(float(colour.mGreen));
                out.colours[i].values.push_back(float(colour.mBlue));
                out.colours[i].values.push_back(float(colour.mAlpha));
            }
        }
    }
    for (const auto& edge : shared)
        if (edge.second.size() == 2 && !(edge.second[0].second & edge.second[1].second))
            for (const auto& use : edge.second) out.hard[use.first] = 1;
    out.userNormals = normals && !computedNormals;
    if (const FbxGeometryElementCrease* element = mesh->GetElementVertexCrease(0)) {
        out.vertexCreases.assign(size_t(vertices), 0.0);
        bool any = false;
        for (int v = 0; v < vertices; ++v) {
            double crease = 0.0;
            ElementValue(element, v, -1, -1, -1, crease);
            out.vertexCreases[size_t(v)] = crease * kFullCrease;
            any = any || crease != 0.0;
        }
        if (!any) out.vertexCreases.clear();
    }
    if (dropped) notes.push_back(who + L": " + std::to_wstring(dropped) + L" polygon(s) with fewer than three usable corners left out");
    return !out.polygonSizes.empty();
}

// Whether the node has no pivots or offsets (pre and post rotation are looked at separately).
bool NoPivots(const FbxNode* node) {
    auto zero = [](const FbxVector4& v) { return std::fabs(v[0]) < 1e-9 && std::fabs(v[1]) < 1e-9 && std::fabs(v[2]) < 1e-9; };
    const FbxNode::EPivotSet set = FbxNode::eSourcePivot;
    return zero(node->GetRotationOffset(set)) && zero(node->GetRotationPivot(set)) && zero(node->GetScalingOffset(set)) && zero(node->GetScalingPivot(set));
}

}  // namespace

bool ExportFbx(const std::wstring& path, const Scene& in, const ExportOptions& options, std::vector<std::wstring>& notes, std::wstring& error) {
    Manager manager = NewManager();
    if (!manager) { error = L"the FBX SDK could not be started"; return false; }
    FbxScene* scene = FbxScene::Create(manager.get(), "scene");
    scene->GetGlobalSettings().SetAxisSystem(FbxAxisSystem::MayaYUp);
    scene->GetGlobalSettings().SetSystemUnit(FbxSystemUnit::cm);
    const double scale = in.centimetresPerUnit;

    std::vector<FbxSurfaceMaterial*> materials;
    for (const Material& m : in.materials) materials.push_back(WriteMaterial(scene, m));
    std::vector<FbxNode*> nodes(in.nodes.size(), nullptr);
    std::map<int, FbxMesh*> shared;   // meshes already written, for the nodes that name them again
    auto number = [](FbxNode* node, const char* what, int value) {
        FbxProperty mark = FbxProperty::Create(node, FbxIntDT, what);
        mark.ModifyFlag(FbxPropertyFlags::eUserDefined, true);
        mark.Set(FbxInt(value));
    };
    for (size_t i = 0; i < in.nodes.size(); ++i) {
        const Node& n = in.nodes[i];
        const std::string name = Utf8(n.name);
        FbxNode* node = FbxNode::Create(scene, name.c_str());
        nodes[i] = node;
        if (n.model) number(node, kModel, int(i));
        if (n.instanceOf >= 0) number(node, kInstanceOf, n.instanceOf);
        if (n.instanced) number(node, kInstanced, 1);
        FbxNode* parent = n.parent >= 0 && size_t(n.parent) < i ? nodes[size_t(n.parent)] : scene->GetRootNode();
        parent->AddChild(node);
        const EFbxRotationOrder order = kOrders[int(n.rotationOrder)];
        if (order != eEulerXYZ) {
            node->SetRotationOrder(FbxNode::eSourcePivot, order);
            node->SetRotationActive(true);   // the order counts only then
        }
        node->SetTransformationInheritType(n.softimageScaling ? FbxTransform::eInheritRrSs : FbxTransform::eInheritRSrs);
        node->LclTranslation.Set(FbxDouble3(n.translation[0] * scale, n.translation[1] * scale, n.translation[2] * scale));
        node->LclRotation.Set(FbxDouble3(n.rotation[0], n.rotation[1], n.rotation[2]));
        node->LclScaling.Set(FbxDouble3(n.scale[0], n.scale[1], n.scale[2]));
        const FbxVector4 own = TurnOf(n);
        const FbxVector4 above = n.parent >= 0 && size_t(n.parent) < i ? TurnOf(in.nodes[size_t(n.parent)]) : FbxVector4(0, 0, 0);
        if (Turned(own)) {
            node->SetRotationActive(true);
            node->SetRotationOrder(FbxNode::eSourcePivot, order);
            node->SetPostRotation(FbxNode::eSourcePivot, Turn(own).Inverse().GetR());
        }
        if (Turned(above)) {   // under a camera or light: the parent's turn is taken out again
            const FbxAMatrix back = Turn(above).Inverse();
            node->SetRotationActive(true);
            node->SetRotationOrder(FbxNode::eSourcePivot, order);
            node->SetPreRotation(FbxNode::eSourcePivot, back.GetR());
            const FbxVector4 t = back.MultT(FbxVector4(n.translation[0] * scale, n.translation[1] * scale, n.translation[2] * scale));
            node->LclTranslation.Set(FbxDouble3(t[0], t[1], t[2]));
        }
        if (n.camera >= 0) { node->SetNodeAttribute(WriteCamera(scene, in.cameras[size_t(n.camera)], name.c_str(), scale)); continue; }
        if (n.light >= 0) { node->SetNodeAttribute(WriteLight(scene, in.lights[size_t(n.light)], name.c_str())); continue; }
        if (n.mesh >= 0 && size_t(n.mesh) < in.meshes.size()) {
            const Mesh& mesh = in.meshes[size_t(n.mesh)];
            // a mesh moved by bones or shapes belongs to its one node
            const bool alone = !mesh.bones.empty() || !mesh.shapes.empty();
            const auto before = alone ? shared.end() : shared.find(n.mesh);
            FbxMesh* written = before != shared.end() ? before->second : WriteMesh(scene, mesh, name.c_str(), scale);
            if (!alone) shared[n.mesh] = written;
            node->SetNodeAttribute(written);
            for (int slot : n.materials) node->AddMaterial(materials[size_t(slot)]);
            if (!n.materials.empty() && !written->GetElementMaterial()) {
                FbxGeometryElementMaterial* element = written->CreateElementMaterial();
                element->SetReferenceMode(FbxGeometryElement::eIndexToDirect);
                if (mesh.polygonMaterials.size() == mesh.polygonSizes.size()) {
                    element->SetMappingMode(FbxGeometryElement::eByPolygon);
                    for (int slot : mesh.polygonMaterials) element->GetIndexArray().Add(slot);
                } else {
                    element->SetMappingMode(FbxGeometryElement::eAllSame);
                    element->GetIndexArray().Add(0);
                }
            }
            if (!mesh.userNormals) {
                FbxProperty mark = FbxProperty::Create(node, FbxBoolDT, kComputedNormals);
                mark.ModifyFlag(FbxPropertyFlags::eUserDefined, true);
                mark.Set(FbxBool(true));
            }
        } else if (n.joint) {
            FbxSkeleton* bone = FbxSkeleton::Create(scene, name.c_str());
            bone->SetSkeletonType(FbxSkeleton::eLimbNode);   // (a "root" bone is taken for the skeleton itself by some)
            node->SetNodeAttribute(bone);
        } else {
            node->SetNodeAttribute(FbxNull::Create(scene, name.c_str()));
        }
    }

    // skin comes after all nodes are there: a bone may be listed after the mesh it moves
    FbxPose* pose = FbxPose::Create(scene, "BindPose");
    pose->SetIsBindPose(true);
    for (size_t i = 0; i < in.nodes.size(); ++i) {
        const Node& n = in.nodes[i];
        if (n.mesh >= 0 && nodes[i]->GetMesh() && (!in.meshes[size_t(n.mesh)].bones.empty() || !in.meshes[size_t(n.mesh)].shapes.empty())) WriteDeformers(scene, in.meshes[size_t(n.mesh)], nodes[i]->GetMesh(), nodes, scale, pose);
    }
    if (pose->GetCount()) scene->AddPose(pose); else pose->Destroy();

    if (in.Animated()) WriteAnimation(scene, in, nodes, scale);

    FbxIOPluginRegistry* registry = manager->GetIOPluginRegistry();
    int format = registry->GetNativeWriterFormat();
    if (options.ascii) {
        const int text = registry->FindWriterIDByDescription("FBX ascii (*.fbx)");
        if (text >= 0) format = text; else notes.push_back(L"the SDK offers no text layout: written as binary");
    }
    FbxExporter* exporter = FbxExporter::Create(manager.get(), "");
    bool ok = exporter->Initialize(Utf8(path).c_str(), format, manager->GetIOSettings());
    manager->GetIOSettings()->SetBoolProp(EXP_FBX_EMBEDDED, options.embedTextures);
    if (ok) {
        exporter->SetFileExportVersion(FBX_2020_00_COMPATIBLE);
        ok = exporter->Export(scene);
    }
    if (!ok) error = Wide(exporter->GetStatus().GetErrorString());
    exporter->Destroy();
    return ok;
}

namespace {

// Whether an instance still lists what its model holds. (Another program may have changed one of the copies, and then
// they are better kept as the separate objects they are.)
bool SameAsModel(const Scene& scene, int model, int instance) {
    auto below = [&](int top, bool marked) {
        std::vector<int> found;
        std::vector<char> in(scene.nodes.size(), 0);
        for (size_t i = size_t(top) + 1; i < scene.nodes.size(); ++i) {
            const int up = scene.nodes[i].parent;
            if (up != top && (up < 0 || !in[size_t(up)])) continue;
            if (up == top && marked && !scene.nodes[i].instanced) continue;   // the instance's own child
            in[i] = 1;
            found.push_back(int(i));
        }
        return found;
    };
    const std::vector<int> a = below(model, false), b = below(instance, true);
    if (a.size() != b.size()) return false;
    for (size_t k = 0; k < a.size(); ++k) {
        const Node& x = scene.nodes[size_t(a[k])];
        const Node& y = scene.nodes[size_t(b[k])];
        const auto from = [&](const std::vector<int>& list, int node) { return int(std::find(list.begin(), list.end(), node) - list.begin()); };
        if (x.name != y.name || (x.parent == model) != (y.parent == instance)) return false;
        if (x.parent != model && from(a, x.parent) != from(b, y.parent)) return false;
        for (int i = 0; i < 3; ++i)
            if (std::fabs(x.translation[i] - y.translation[i]) > 1e-4 || std::fabs(x.rotation[i] - y.rotation[i]) > 1e-4 || std::fabs(x.scale[i] - y.scale[i]) > 1e-4) return false;
        if ((x.mesh < 0) != (y.mesh < 0) || (x.camera < 0) != (y.camera < 0) || (x.light < 0) != (y.light < 0) || x.materials != y.materials) return false;
        if (x.mesh >= 0 && x.mesh != y.mesh) {
            const Mesh& p = scene.meshes[size_t(x.mesh)];
            const Mesh& q = scene.meshes[size_t(y.mesh)];
            if (p.cornerVertices != q.cornerVertices || p.positions.size() != q.positions.size()) return false;
            for (size_t i = 0; i < p.positions.size(); ++i) if (std::fabs(p.positions[i] - q.positions[i]) > 1e-4) return false;
        }
    }
    return true;
}

}  // namespace

bool ImportFbx(const std::wstring& path, Scene& out, const ImportOptions& options, std::vector<std::wstring>& notes, std::wstring& error) {
    Manager manager = NewManager();
    if (!manager) { error = L"the FBX SDK could not be started"; return false; }
    FbxImporter* importer = FbxImporter::Create(manager.get(), "");
    FbxScene* scene = FbxScene::Create(manager.get(), "scene");
    if (!importer->Initialize(Utf8(path).c_str(), -1, manager->GetIOSettings()) || !importer->Import(scene)) {
        error = Wide(importer->GetStatus().GetErrorString());
        importer->Destroy();
        return false;
    }
    importer->Destroy();

    if (scene->GetGlobalSettings().GetAxisSystem() != FbxAxisSystem::MayaYUp) FbxAxisSystem::MayaYUp.DeepConvertScene(scene);
    out.centimetresPerUnit = options.centimetresPerUnit;
    const double scale = scene->GetGlobalSettings().GetSystemUnit().GetScaleFactor() / out.centimetresPerUnit;
    FbxAnimLayer* layer = nullptr;
    if (options.animation && scene->GetSrcObjectCount<FbxAnimCurve>() > 0)
        if (FbxAnimStack* stack = scene->GetSrcObject<FbxAnimStack>(0)) {
            scene->SetCurrentAnimationStack(stack);
            layer = stack->GetMember<FbxAnimLayer>(0);
            const FbxTime::EMode mode = scene->GetGlobalSettings().GetTimeMode();
            const double rate = mode == FbxTime::eCustom ? scene->GetGlobalSettings().GetCustomFrameRate() : FbxTime::GetFrameRate(mode);
            if (rate > 0) out.frameRate = rate;
            const FbxTimeSpan span = stack->GetLocalTimeSpan();
            out.firstFrame = int(std::floor(span.GetStart().GetSecondDouble() * out.frameRate + 0.5));
            out.lastFrame = int(std::floor(span.GetStop().GetSecondDouble() * out.frameRate + 0.5));
            if (out.lastFrame < out.firstFrame || out.Frames() > 100000) { layer = nullptr; out.lastFrame = out.firstFrame; notes.push_back(L"the animation's time range cannot be used"); }
            if (scene->GetSrcObjectCount<FbxAnimStack>() > 1) notes.push_back(L"only the file's first animation take is imported");
        }
    const size_t cut = path.find_last_of(L"\\/");
    const std::wstring folder = cut == std::wstring::npos ? std::wstring(L".") : path.substr(0, cut);
    std::map<const FbxSurfaceMaterial*, int> known;
    auto materialIndex = [&](FbxSurfaceMaterial* m) {
        auto at = known.find(m);
        if (at == known.end()) {
            at = known.emplace(m, int(out.materials.size())).first;
            out.materials.push_back(m ? ReadMaterial(m, folder) : Material());
        }
        return at->second;
    };

    struct Skinned { FbxNode* node; FbxAMatrix geometric; int mesh; };
    std::vector<Skinned> skinned;
    std::map<const FbxNode*, int> placed;
    // a mesh used by several nodes is read once; a node with materials or an offset of its own gets its own
    std::map<std::tuple<const FbxMesh*, std::vector<double>, bool, std::vector<int>>, int> read;
    std::map<int, int> models;                       // the file's number for a model, and its node here
    std::vector<std::pair<int, int>> instances;      // an instance's node here, and its model's number
    struct Item { FbxNode* node; int parent; };
    std::vector<Item> stack;
    FbxNode* root = scene->GetRootNode();
    for (int i = root ? root->GetChildCount() : 0; i-- > 0;) stack.push_back({root->GetChild(i), -1});
    while (!stack.empty()) {
        const Item item = stack.back();
        stack.pop_back();
        FbxNode* node = item.node;
        Node n;
        n.name = Wide(node->GetName());
        n.parent = item.parent;
        FbxTransform::EInheritType inherit = FbxTransform::eInheritRSrs;
        node->GetTransformationInheritType(inherit);
        n.softimageScaling = inherit == FbxTransform::eInheritRrSs;

        // the turn a camera or light in the file has against Softimage's, its own and its parent's
        auto turnOf = [](FbxNode* k) {
            const FbxNodeAttribute* what = k ? k->GetNodeAttribute() : nullptr;
            if (!what) return FbxVector4(0, 0, 0);
            return what->GetAttributeType() == FbxNodeAttribute::eCamera ? CameraTurn() : what->GetAttributeType() == FbxNodeAttribute::eLight ? LightTurn() : FbxVector4(0, 0, 0);
        };
        const FbxAMatrix own = Turn(turnOf(node)), above = Turn(turnOf(node->GetParent()));
        // our own files carry exactly these turns as post and pre rotation: then the file's numbers are Softimage's
        auto same = [](const FbxAMatrix& a, const FbxAMatrix& b) {
            for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) if (std::fabs(a.Get(i, j) - b.Get(i, j)) > 1e-6) return false;
            return true;
        };
        const bool active = node->GetRotationActive();
        const FbxAMatrix pre = Turn(active ? node->GetPreRotation(FbxNode::eSourcePivot) : FbxVector4(0, 0, 0));
        const FbxAMatrix post = Turn(active ? node->GetPostRotation(FbxNode::eSourcePivot) : FbxVector4(0, 0, 0));
        const bool direct = NoPivots(node) && same(pre, above.Inverse()) && same(post, own.Inverse());

        auto sample = [&](const FbxTime& time, double values[9]) {
            FbxDouble3 t, r, s;
            if (direct) {
                t = node->LclTranslation.EvaluateValue(time); r = node->LclRotation.EvaluateValue(time); s = node->LclScaling.EvaluateValue(time);
                const FbxVector4 turned = above.MultT(FbxVector4(t[0], t[1], t[2]));
                for (int i = 0; i < 3; ++i) t[i] = turned[i];
            } else {   // pivots and the like: the transform they add up to
                const FbxAMatrix m = above * node->EvaluateLocalTransform(time) * own.Inverse();
                const FbxVector4 a = m.GetT(), b = m.GetR(), c = m.GetS();
                for (int i = 0; i < 3; ++i) { t[i] = a[i]; r[i] = b[i]; s[i] = c[i]; }
            }
            for (int i = 0; i < 3; ++i) { values[i] = t[i] * scale; values[3 + i] = r[i]; values[6 + i] = s[i]; }
        };
        double rest[9];
        sample(FBXSDK_TIME_INFINITE, rest);
        for (int i = 0; i < 3; ++i) { n.translation[i] = rest[i]; n.rotation[i] = rest[3 + i]; n.scale[i] = rest[6 + i]; }
        if (direct && node->GetRotationActive()) {
            EFbxRotationOrder order = eEulerXYZ;
            node->GetRotationOrder(FbxNode::eSourcePivot, order);
            for (int i = 0; i < 6; ++i) if (kOrders[i] == order) n.rotationOrder = RotationOrder(i);
        }
        if (layer && (node->LclTranslation.GetCurveNode(layer) || node->LclRotation.GetCurveNode(layer) || node->LclScaling.GetCurveNode(layer))) {
            n.track.resize(size_t(out.Frames()) * 9);
            for (int f = 0; f < out.Frames(); ++f) {
                FbxTime time;
                time.SetSecondDouble((out.firstFrame + f) / out.frameRate);
                sample(time, &n.track[size_t(f) * 9]);
            }
            if (!direct) Unroll(n.track);
        }

        auto number = [&](const char* what) {
            const FbxProperty mark = node->FindProperty(what);
            return options.instances && mark.IsValid() ? int(mark.Get<FbxInt>()) : -1;
        };
        n.instanced = number(kInstanced) > 0;
        if (number(kModel) >= 0) models[number(kModel)] = int(out.nodes.size());
        if (number(kInstanceOf) >= 0) instances.push_back({int(out.nodes.size()), number(kInstanceOf)});

        const FbxNodeAttribute* attribute = node->GetNodeAttribute();
        if (attribute && attribute->GetAttributeType() == FbxNodeAttribute::eMesh) {
            const FbxProperty mark = node->FindProperty(kComputedNormals);
            const FbxAMatrix geometric(node->GetGeometricTranslation(FbxNode::eSourcePivot), node->GetGeometricRotation(FbxNode::eSourcePivot),
                                       node->GetGeometricScaling(FbxNode::eSourcePivot));
            const bool computed = mark.IsValid() && mark.Get<FbxBool>();
            if (options.materials)
                for (int i = 0; i < node->GetMaterialCount(); ++i) n.materials.push_back(materialIndex(node->GetMaterial(i)));
            const bool alone = !options.instances || node->GetMesh()->GetDeformerCount() > 0;
            const auto key = std::make_tuple(static_cast<const FbxMesh*>(node->GetMesh()),
                                             std::vector<double>(&geometric.Double44()[0][0], &geometric.Double44()[0][0] + 16), computed, n.materials);
            const auto known_ = alone ? read.end() : read.find(key);
            Mesh mesh;
            if (known_ != read.end()) {
                n.mesh = known_->second;
            } else if (ReadMesh(node->GetMesh(), geometric, scale, computed, n.name, mesh, notes)) {
                if (n.materials.size() < 2) mesh.polygonMaterials.clear();
                for (int& slot : mesh.polygonMaterials) if (slot < 0 || slot >= int(n.materials.size())) slot = 0;
                ReadShapes(node->GetMesh(), geometric, scale, layer, out, mesh);
                if (node->GetMesh()->GetDeformerCount(FbxDeformer::eSkin)) skinned.push_back({node, geometric, int(out.meshes.size())});
                n.mesh = int(out.meshes.size());
                out.meshes.push_back(std::move(mesh));
                if (!alone) read[key] = n.mesh;
            }
            if (n.mesh < 0) n.materials.clear();
        } else if (attribute && attribute->GetAttributeType() == FbxNodeAttribute::eCamera) {
            FbxCamera* camera = node->GetCamera();
            n.camera = int(out.cameras.size());
            out.cameras.push_back(ReadCamera(camera, scale));
            const bool focal = layer && camera->FocalLength.GetCurveNode(layer), angle = layer && camera->FieldOfView.GetCurveNode(layer);
            if (focal || angle)
                for (int f = 0; f < out.Frames(); ++f) {
                    FbxTime time;
                    time.SetSecondDouble((out.firstFrame + f) / out.frameRate);
                    n.fieldOfView.push_back(angle ? double(camera->FieldOfView.EvaluateValue(time))
                                                  : 2.0 * std::atan(camera->GetApertureWidth() * 25.4 / (2.0 * double(camera->FocalLength.EvaluateValue(time)))) * 180.0 / FBXSDK_PI);
                }
        } else if (attribute && attribute->GetAttributeType() == FbxNodeAttribute::eLight) {
            FbxLight* light = node->GetLight();
            n.light = int(out.lights.size());
            out.lights.push_back(ReadLight(light));
            if (layer && light->Intensity.GetCurveNode(layer))
                for (int f = 0; f < out.Frames(); ++f) {
                    FbxTime time;
                    time.SetSecondDouble((out.firstFrame + f) / out.frameRate);
                    n.intensity.push_back(double(light->Intensity.EvaluateValue(time)) / kIntensity);
                }
        } else if (attribute && attribute->GetAttributeType() != FbxNodeAttribute::eNull && attribute->GetAttributeType() != FbxNodeAttribute::eSkeleton) {
            notes.push_back(n.name + L": this kind of object is not imported; it comes in as a plain node");
        }
        n.joint = attribute && attribute->GetAttributeType() == FbxNodeAttribute::eSkeleton;
        const int index = int(out.nodes.size());
        placed[node] = index;
        out.nodes.push_back(std::move(n));
        for (int i = node->GetChildCount(); i-- > 0;) stack.push_back({node->GetChild(i), index});
    }
    for (const Skinned& s : skinned)
        ReadSkin(s.node->GetMesh(), s.geometric, scale, placed, out, out.meshes[size_t(s.mesh)], Wide(s.node->GetName()), notes);
    if (out.nodes.empty()) { error = L"the file holds no objects"; return false; }
    for (const auto& instance : instances) {
        const auto at = models.find(instance.second);
        if (at == models.end()) continue;   // its model did not travel: the copies stay
        int up = instance.first;
        while (up >= 0 && up != at->second) up = out.nodes[size_t(up)].parent;
        if (up == at->second) continue;
        if (!SameAsModel(out, at->second, instance.first)) { notes.push_back(out.nodes[size_t(instance.first)].name + L": no longer like its model, imported as separate objects"); continue; }
        out.nodes[size_t(instance.first)].instanceOf = at->second;
        out.nodes[size_t(at->second)].model = true;
    }
    if (options.materials && options.findTextures) AddTexturesBeside(path, out, notes);
    for (const Material& m : out.materials)
        for (int i = 0; i < MapCount; ++i)
            if (!m.maps[i].empty() && !Exists(m.maps[i])) notes.push_back(m.name + L": picture not found: " + m.maps[i]);
    return true;
}

}  // namespace xf
