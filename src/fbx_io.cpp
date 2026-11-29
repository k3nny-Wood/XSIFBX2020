#include "fbx_io.h"
#include <windows.h>
#include <fbxsdk.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <tuple>

namespace xf {
namespace {

// Softimage's creases run from 0 to 10, a file's from 0 to 1
constexpr double kFullCrease = 10.0;

// on a node whose normals are only what its hard edges give: an import then leaves them to the program
const char* const kComputedNormals = "XsiFbxComputedNormals";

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
    for (int p = 0; p < int(in.polygonSizes.size()); ++p)
        for (int k = 0; k < in.polygonSizes[p]; ++k, ++c) {
            const int e = mesh->GetMeshEdgeIndexForPolygon(p, k);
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
    for (int p = 0; p < polygons; ++p) {
        const int size = mesh->GetPolygonSize(p);
        bool usable = size >= 3;
        for (int k = 0; usable && k < size; ++k) { const int v = mesh->GetPolygonVertex(p, k); usable = v >= 0 && v < vertices; }
        if (!usable) { corner += size > 0 ? size : 0; ++dropped; continue; }
        out.polygonSizes.push_back(size);
        for (int k = 0; k < size; ++k, ++corner) {
            const int v = mesh->GetPolygonVertex(p, k);
            const size_t at = out.cornerVertices.size();
            out.cornerVertices.push_back(v);
            const int edge = mesh->GetMeshEdgeCount() ? mesh->GetMeshEdgeIndexForPolygon(p, k) : -1;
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
    if (dropped) notes.push_back(who + L": " + std::to_wstring(dropped) + L" polygon(s) with fewer than three usable corners left out");
    return !out.polygonSizes.empty();
}

// Whether the node's transform is only translation, rotation and scale, so that the file's own numbers can be taken.
bool Plain(const FbxNode* node) {
    auto zero = [](const FbxVector4& v) { return std::fabs(v[0]) < 1e-9 && std::fabs(v[1]) < 1e-9 && std::fabs(v[2]) < 1e-9; };
    const FbxNode::EPivotSet set = FbxNode::eSourcePivot;
    if (!zero(node->GetRotationOffset(set)) || !zero(node->GetRotationPivot(set)) || !zero(node->GetScalingOffset(set)) || !zero(node->GetScalingPivot(set))) return false;
    return !node->GetRotationActive() || (zero(node->GetPreRotation(set)) && zero(node->GetPostRotation(set)));
}

}  // namespace

bool ExportFbx(const std::wstring& path, const Scene& in, const ExportOptions& options, std::vector<std::wstring>& notes, std::wstring& error) {
    Manager manager = NewManager();
    if (!manager) { error = L"the FBX SDK could not be started"; return false; }
    FbxScene* scene = FbxScene::Create(manager.get(), "scene");
    scene->GetGlobalSettings().SetAxisSystem(FbxAxisSystem::MayaYUp);
    scene->GetGlobalSettings().SetSystemUnit(FbxSystemUnit::cm);
    const double scale = in.centimetresPerUnit;

    std::vector<FbxNode*> nodes(in.nodes.size(), nullptr);
    for (size_t i = 0; i < in.nodes.size(); ++i) {
        const Node& n = in.nodes[i];
        const std::string name = Utf8(n.name);
        FbxNode* node = FbxNode::Create(scene, name.c_str());
        nodes[i] = node;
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
        if (n.mesh >= 0 && size_t(n.mesh) < in.meshes.size()) {
            const Mesh& mesh = in.meshes[size_t(n.mesh)];
            node->SetNodeAttribute(WriteMesh(scene, mesh, name.c_str(), scale));
            if (!mesh.userNormals) {
                FbxProperty mark = FbxProperty::Create(node, FbxBoolDT, kComputedNormals);
                mark.ModifyFlag(FbxPropertyFlags::eUserDefined, true);
                mark.Set(FbxBool(true));
            }
        } else {
            node->SetNodeAttribute(FbxNull::Create(scene, name.c_str()));
        }
    }

    FbxIOPluginRegistry* registry = manager->GetIOPluginRegistry();
    int format = registry->GetNativeWriterFormat();
    if (options.ascii) {
        const int text = registry->FindWriterIDByDescription("FBX ascii (*.fbx)");
        if (text >= 0) format = text; else notes.push_back(L"the SDK offers no text layout: written as binary");
    }
    FbxExporter* exporter = FbxExporter::Create(manager.get(), "");
    bool ok = exporter->Initialize(Utf8(path).c_str(), format, manager->GetIOSettings());
    if (ok) {
        exporter->SetFileExportVersion(FBX_2020_00_COMPATIBLE);
        ok = exporter->Export(scene);
    }
    if (!ok) error = Wide(exporter->GetStatus().GetErrorString());
    exporter->Destroy();
    return ok;
}

bool ImportFbx(const std::wstring& path, Scene& out, std::vector<std::wstring>& notes, std::wstring& error) {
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
    const double scale = scene->GetGlobalSettings().GetSystemUnit().GetScaleFactor() / out.centimetresPerUnit;
    if (scene->GetSrcObjectCount<FbxAnimStack>() > 0 && scene->GetSrcObjectCount<FbxAnimCurve>() > 0) notes.push_back(L"animation is not imported yet");
    if (scene->GetMaterialCount() > 0) notes.push_back(L"materials are not imported yet");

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

        FbxDouble3 t, r, s;
        if (Plain(node)) {
            t = node->LclTranslation.Get(); r = node->LclRotation.Get(); s = node->LclScaling.Get();
            if (node->GetRotationActive()) {
                EFbxRotationOrder order = eEulerXYZ;
                node->GetRotationOrder(FbxNode::eSourcePivot, order);
                for (int i = 0; i < 6; ++i) if (kOrders[i] == order) n.rotationOrder = RotationOrder(i);
            }
        } else {   // pivots and the like: the transform they add up to
            const FbxAMatrix m = node->EvaluateLocalTransform();
            const FbxVector4 a = m.GetT(), b = m.GetR(), c = m.GetS();
            for (int i = 0; i < 3; ++i) { t[i] = a[i]; r[i] = b[i]; s[i] = c[i]; }
        }
        for (int i = 0; i < 3; ++i) { n.translation[i] = t[i] * scale; n.rotation[i] = r[i]; n.scale[i] = s[i]; }

        const FbxNodeAttribute* attribute = node->GetNodeAttribute();
        if (attribute && attribute->GetAttributeType() == FbxNodeAttribute::eMesh) {
            const FbxProperty mark = node->FindProperty(kComputedNormals);
            const FbxAMatrix geometric(node->GetGeometricTranslation(FbxNode::eSourcePivot), node->GetGeometricRotation(FbxNode::eSourcePivot),
                                       node->GetGeometricScaling(FbxNode::eSourcePivot));
            Mesh mesh;
            if (ReadMesh(node->GetMesh(), geometric, scale, mark.IsValid() && mark.Get<FbxBool>(), n.name, mesh, notes)) {
                n.mesh = int(out.meshes.size());
                out.meshes.push_back(std::move(mesh));
            }
        } else if (attribute && attribute->GetAttributeType() != FbxNodeAttribute::eNull) {
            notes.push_back(n.name + L": cameras, lights, bones and curves are not imported yet; it comes in as a plain node");
        }
        const int index = int(out.nodes.size());
        out.nodes.push_back(std::move(n));
        for (int i = node->GetChildCount(); i-- > 0;) stack.push_back({node->GetChild(i), index});
    }
    if (out.nodes.empty()) { error = L"the file holds no objects"; return false; }
    return true;
}

}  // namespace xf
