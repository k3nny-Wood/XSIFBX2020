#include "xsi_scene.h"
#include "xsi_materials.h"
#include "xsi_extras.h"
#include "xsi_skin.h"
#include <xsi_application.h>
#include <xsi_clusterproperty.h>
#include <xsi_clusterpropertybuilder.h>
#include <xsi_geometryaccessor.h>
#include <xsi_kinematics.h>
#include <xsi_kinematicstate.h>
#include <xsi_meshbuilder.h>
#include <xsi_null.h>
#include <xsi_polygonmesh.h>
#include <xsi_primitive.h>
#include <cfloat>
#include <set>

using namespace XSI;

namespace {

const wchar_t* const kTransform[3][3] = {{L"posx", L"posy", L"posz"}, {L"rotx", L"roty", L"rotz"}, {L"sclx", L"scly", L"sclz"}};

std::wstring Text(const CString& s) { return s.GetWideString(); }

// A property's name without the object and cluster in front of it.
std::wstring ShortName(const ClusterProperty& p) { return Text(p.GetName()); }

void ReadTransform(const X3DObject& object, xf::Node& node) {
    const KinematicState local = object.GetKinematics().GetLocal();
    double* values[3] = {node.translation, node.rotation, node.scale};
    for (int part = 0; part < 3; ++part)
        for (int axis = 0; axis < 3; ++axis) values[part][axis] = double(local.GetParameterValue(kTransform[part][axis]));
    const long order = long(LONG(local.GetParameterValue(L"rotorder")));
    node.rotationOrder = order >= 0 && order < 6 ? xf::RotationOrder(order) : xf::RotationOrder::XYZ;
    const CValue scaling = local.GetParameterValue(L"siscaling");
    if (!scaling.IsEmpty()) node.softimageScaling = bool(scaling);
}

void WriteTransform(const xf::Node& node, X3DObject& object) {
    KinematicState local = object.GetKinematics().GetLocal();
    local.PutParameterValue(L"rotorder", CValue(LONG(node.rotationOrder)));
    local.PutParameterValue(L"siscaling", CValue(node.softimageScaling));
    const double* values[3] = {node.translation, node.rotation, node.scale};
    for (int part = 0; part < 3; ++part)
        for (int axis = 0; axis < 3; ++axis) local.PutParameterValue(kTransform[part][axis], CValue(values[part][axis]));
}

// A cluster property's values, given per node by Softimage, put in corner order.
bool PerCorner(const ClusterProperty& property, const CLongArray& cornerNodes, int width, std::vector<float>& out) {
    CFloatArray values;
    CBitArray set;
    property.GetValues(values, set);
    const LONG size = property.GetValueSize(), nodes = size > 0 ? values.GetCount() / size : 0;
    if (size < 1) return false;
    out.assign(size_t(cornerNodes.GetCount()) * width, 0.0f);
    for (LONG c = 0; c < cornerNodes.GetCount(); ++c) {
        const LONG n = cornerNodes[c];
        if (n < 0 || n >= nodes) return false;
        for (int k = 0; k < width && k < size; ++k) out[size_t(c) * width + k] = values[n * size + k];
    }
    return true;
}

// XSI does not load stored user normals by itself, and gives wrong normals until something has asked for them.
// true: the mesh has user normals.
bool LoadUserNormals(const CGeometryAccessor& acc) {
    const CRefArray stored = acc.GetUserNormals();
    for (LONG i = 0; i < stored.GetCount(); ++i) {
        const CDoubleArray unused = ClusterProperty(stored[i]).GetElements().GetArray();
        (void)unused;
    }
    return stored.GetCount() > 0;
}

bool ReadMesh(const X3DObject& object, xf::Mesh& out, MaterialReader& materials, xf::Scene& scene, std::vector<int>& slots, std::vector<std::wstring>& notes) {
    // a skinned or shaped mesh is read as it is modelled: the envelope and the shapes travel beside it
    const siConstructionMode mode = HasDeformers(object) ? siConstructionModeModeling : siConstructionModeSecondaryShape;
    const EnvelopeOff unbound(object);
    const PolygonMesh mesh(object.GetActivePrimitive().GetGeometry(DBL_MAX, mode));
    if (!mesh.IsValid()) return false;
    const CGeometryAccessor acc = mesh.GetGeometryAccessor(mode, siCatmullClark, 0);

    out.userNormals = LoadUserNormals(acc);

    CDoubleArray positions;
    CLongArray sizes, vertices, nodes, edges;
    acc.GetVertexPositions(positions);
    acc.GetPolygonVerticesCount(sizes);
    acc.GetVertexIndices(vertices);
    acc.GetNodeIndices(nodes);
    acc.GetEdgeIndices(edges);
    const LONG corners = vertices.GetCount();
    if (nodes.GetCount() != corners || edges.GetCount() != corners) { notes.push_back(Text(object.GetName()) + L": the mesh's tables do not fit together, left out"); return false; }
    out.positions.assign(size_t(positions.GetCount()), 0.0);
    for (LONG i = 0; i < positions.GetCount(); ++i) out.positions[size_t(i)] = positions[i];
    out.polygonSizes.resize(size_t(sizes.GetCount()));
    for (LONG i = 0; i < sizes.GetCount(); ++i) out.polygonSizes[size_t(i)] = int(sizes[i]);
    out.cornerVertices.resize(size_t(corners));
    for (LONG i = 0; i < corners; ++i) out.cornerVertices[size_t(i)] = int(vertices[i]);

    CFloatArray normals;
    acc.GetNodeNormals(normals);
    out.normals.assign(size_t(corners) * 3, 0.0f);
    for (LONG c = 0; c < corners; ++c)
        if (nodes[c] >= 0 && nodes[c] * 3 + 2 < normals.GetCount())
            for (int k = 0; k < 3; ++k) out.normals[size_t(c) * 3 + k] = normals[nodes[c] * 3 + k];

    CBitArray hard;
    CFloatArray creases;
    acc.GetHardEdges(hard);
    acc.GetEdgeCreaseValues(creases);
    out.hard.assign(size_t(corners), 0);
    out.creases.assign(size_t(corners), 0.0f);
    for (LONG c = 0; c < corners; ++c) {
        const LONG e = edges[c];
        if (e >= 0 && e < hard.GetCount()) out.hard[size_t(c)] = hard[e] ? 1 : 0;
        if (e >= 0 && e < creases.GetCount()) out.creases[size_t(c)] = creases[e];
    }

    auto layers = [&](const CRefArray& properties, int width, std::vector<xf::Layer>& into) {
        for (LONG i = 0; i < properties.GetCount(); ++i) {
            const ClusterProperty property(properties[i]);
            xf::Layer layer;
            layer.name = ShortName(property);
            if (PerCorner(property, nodes, width, layer.values)) into.push_back(std::move(layer));
            else notes.push_back(Text(object.GetName()) + L": " + ShortName(property) + L" does not cover the whole mesh, left out");
        }
    };
    CFloatArray pointCreases;
    acc.GetVertexCreaseValues(pointCreases);
    for (LONG i = 0; i < pointCreases.GetCount(); ++i)
        if (pointCreases[i] != 0.0f) {
            out.vertexCreases.assign(pointCreases.GetCount(), 0.0);
            for (LONG k = 0; k < pointCreases.GetCount(); ++k) out.vertexCreases[size_t(k)] = pointCreases[k];
            break;
        }
    layers(acc.GetUVs(), 3, out.uvs);
    layers(acc.GetVertexColors(), 4, out.colours);

    CLongArray used;
    acc.GetPolygonMaterialIndices(used);
    const CRefArray mine = acc.GetMaterials();
    std::vector<int> slotOf(size_t(mine.GetCount()), -1);
    if (used.GetCount() == sizes.GetCount()) {
        out.polygonMaterials.assign(size_t(used.GetCount()), 0);
        for (LONG p = 0; p < used.GetCount(); ++p) {
            const LONG m = used[p];
            if (m < 0 || m >= mine.GetCount()) continue;
            if (slotOf[size_t(m)] < 0) {
                const int index = materials.Add(mine[m], scene);
                if (index < 0) continue;   // the scene's default material is not one of the object's
                slotOf[size_t(m)] = int(slots.size());
                slots.push_back(index);
            }
            out.polygonMaterials[size_t(p)] = slotOf[size_t(m)];
        }
    }
    if (slots.size() < 2) out.polygonMaterials.clear();
    return true;
}

// Fills a new cluster property from values given per corner.
bool FillProperty(const CRef& created, const CLongArray& cornerNodes, LONG nodeCount, const std::vector<float>& values, int width) {
    ClusterProperty property(created);
    if (!property.IsValid() || values.size() != size_t(cornerNodes.GetCount()) * width) return false;
    const LONG size = property.GetValueSize();
    if (size < 1) return false;
    std::vector<float> data(size_t(nodeCount) * size, 0.0f);
    for (LONG c = 0; c < cornerNodes.GetCount(); ++c) {
        const LONG n = cornerNodes[c];
        if (n < 0 || n >= nodeCount) return false;
        for (int k = 0; k < width && k < size; ++k) data[size_t(n) * size + k] = values[size_t(c) * width + k];
    }
    return property.SetValues(data.data(), nodeCount) == CStatus::OK;
}

bool BuildMesh(const xf::Mesh& in, const CString& name, X3DObject& parent, X3DObject& object, std::vector<std::wstring>& notes) {
    const std::wstring who = Text(name);
    const LONG vertices = LONG(in.positions.size() / 3), polygons = LONG(in.polygonSizes.size()), corners = LONG(in.cornerVertices.size());
    long long counted = 0;
    for (int s : in.polygonSizes) counted += s;
    if (!vertices || !polygons || counted != corners) { notes.push_back(who + L": no usable polygons"); return false; }
    for (int v : in.cornerVertices) if (v < 0 || v >= vertices) { notes.push_back(who + L": a polygon names a vertex that is not there"); return false; }

    CMeshBuilder builder;
    if (parent.AddPolygonMesh(name, object, builder) != CStatus::OK) { notes.push_back(who + L": the mesh object could not be made"); return false; }
    std::vector<LONG> sizes(in.polygonSizes.begin(), in.polygonSizes.end()), indices(in.cornerVertices.begin(), in.cornerVertices.end());
    builder.AddVertices(vertices, in.positions.data());
    builder.AddPolygons(polygons, sizes.data(), indices.data());
    const bool hard = in.hard.size() == size_t(corners), creased = in.creases.size() == size_t(corners);
    for (LONG p = 0, c = 0; p < polygons; ++p)
        for (LONG k = 0; k < sizes[size_t(p)]; ++k, ++c) {
            if (hard && in.hard[size_t(c)]) builder.SetHardEdge(p, k, true);
            if (creased && in.creases[size_t(c)] != 0.0f) builder.SetEdgeCreaseValue(p, k, in.creases[size_t(c)]);
        }
    for (LONG v = 0; v < vertices && in.vertexCreases.size() == size_t(vertices); ++v)
        if (in.vertexCreases[size_t(v)] != 0.0) builder.SetVertexCreaseValue(v, float(in.vertexCreases[size_t(v)]));
    const CMeshBuilder::CErrorDescriptor result = builder.Build(false);
    if (result != CStatus::OK) { notes.push_back(who + L": " + Text(result.GetDescription())); return false; }

    PolygonMesh mesh(object.GetActivePrimitive().GetGeometry());
    const CGeometryAccessor acc = mesh.GetGeometryAccessor(siConstructionModeSecondaryShape, siCatmullClark, 0);
    CLongArray nodes;
    acc.GetNodeIndices(nodes);
    const LONG nodeCount = acc.GetNodeCount();
    if (nodes.GetCount() != corners) {   // Softimage dropped polygons it could not use, so per-corner values no longer line up
        notes.push_back(who + L": Softimage did not accept every polygon; normals, UVs and colours were left out");
        return true;
    }
    CClusterPropertyBuilder properties = mesh.GetClusterPropertyBuilder();
    for (const xf::Layer& layer : in.uvs) {
        CString property(layer.name.c_str()), cluster(L"Texture_Coordinates_AUTO");
        if (!FillProperty(properties.AddUV(property, cluster), nodes, nodeCount, layer.values, 3)) notes.push_back(who + L": UV set " + layer.name + L" could not be set");
    }
    for (const xf::Layer& layer : in.colours) {
        CString property(layer.name.c_str()), cluster(L"VertexColorCluster_AUTO");
        const CRef reference = properties.AddVertexColor(property, cluster);
        const ClusterProperty added(reference);
        bool set = false;
        if (added.IsValid()) {   // new sets hold 8 bits per channel; only this command makes one floating point
            const CString name = added.GetName();
            CValueArray arguments;
            arguments.Add(CValue(reference));
            arguments.Add(CValue(LONG(1)));
            CValue unused;
            Application().ExecuteCommand(L"ChangeVertexColorDatatype", arguments, unused);
            // the values go into the converted set, found again by its name
            const CGeometryAccessor now = mesh.GetGeometryAccessor(siConstructionModeSecondaryShape, siCatmullClark, 0);
            CLongArray cornerNodes;
            now.GetNodeIndices(cornerNodes);
            ClusterProperty colour(now.GetVertexColor(name));
            if (colour.IsValid() && cornerNodes.GetCount() == corners && layer.values.size() == size_t(corners) * 4) {
                CClusterPropertyElementArray elements = colour.GetElements();
                CDoubleArray values = elements.GetArray();
                if (values.GetCount() == nodeCount * 4) {
                    for (LONG c = 0; c < corners; ++c)
                        for (int k = 0; k < 4; ++k) values[cornerNodes[c] * 4 + k] = layer.values[size_t(c) * 4 + k];
                    set = elements.PutArray(values) == CStatus::OK;
                }
            }
        }
        if (!set) notes.push_back(who + L": colour set " + layer.name + L" could not be set");
    }
    if (in.userNormals) {
        if (!FillProperty(properties.AddUserNormal(), nodes, nodeCount, in.normals, 3)) notes.push_back(who + L": the normals could not be set");
        else LoadUserNormals(mesh.GetGeometryAccessor(siConstructionModeSecondaryShape, siCatmullClark, 0));
    }
    return true;
}

}  // namespace

void ReadScene(const std::vector<X3DObject>& roots, xf::Scene& scene, std::vector<std::wstring>& notes, bool animation) {
    ReadTimeline(scene);
    std::set<ULONG> seen;
    std::vector<X3DObject> objects;
    MaterialReader materials;
    struct Item { X3DObject object; int parent; };
    std::vector<Item> stack;
    for (size_t i = roots.size(); i-- > 0;) stack.push_back({roots[i], -1});
    while (!stack.empty()) {
        const Item item = stack.back();
        stack.pop_back();
        if (!item.object.IsValid() || !seen.insert(item.object.GetObjectID()).second) continue;
        if (item.object.GetType() == L"Texture Support") continue;   // only Softimage knows these projection helpers
        xf::Node node;
        node.name = Text(item.object.GetName());
        node.parent = item.parent;
        ReadTransform(item.object, node);
        const CString type = item.object.GetType();
        node.joint = type == L"root" || type == L"bone" || type == L"eff";
        if (type == L"polymsh") {
            xf::Mesh mesh;
            if (ReadMesh(item.object, mesh, materials, scene, node.materials, notes)) { node.mesh = int(scene.meshes.size()); scene.meshes.push_back(std::move(mesh)); }
        } else if (type == L"camera") {
            ReadCameraObject(item.object, scene, node);
        } else if (type == L"light") {
            ReadLightObject(item.object, scene, node);
        } else if (type != L"null" && type != L"#model" && type != L"CameraRoot" && type != L"CameraInterest" && !node.joint) {
            notes.push_back(node.name + L": a " + Text(type) + L" is passed on as a plain node");
        }
        if (animation) SampleObject(item.object, scene, node);
        objects.push_back(item.object);
        const int index = int(scene.nodes.size());
        scene.nodes.push_back(std::move(node));
        const CRefArray children = item.object.GetChildren();
        for (LONG i = children.GetCount(); i-- > 0;) {
            const X3DObject child(children[i]);
            if (child.IsValid()) stack.push_back({child, index});
        }
    }
    // once every node is known: chains and neutral poses from world transforms, then envelopes and shapes
    for (size_t i = 0; i < scene.nodes.size(); ++i) ReadFromWorld(objects[i], scene, scene.nodes[i], animation);
    for (size_t i = 0; i < scene.nodes.size(); ++i)
        if (scene.nodes[i].mesh >= 0) ReadDeformers(objects[i], objects, scene, scene.meshes[size_t(scene.nodes[i].mesh)], animation, notes);
}

bool BuildScene(const xf::Scene& scene, X3DObject parent, std::vector<X3DObject>& created, std::vector<std::wstring>& notes) {
    created.assign(scene.nodes.size(), X3DObject());
    bool all = true;
    if (scene.Animated()) WriteTimeline(scene);   // first: keys are placed by the frame rate in force
    MaterialBuilder materials(scene);
    for (size_t i = 0; i < scene.nodes.size(); ++i) {
        const xf::Node& node = scene.nodes[i];
        X3DObject under = node.parent >= 0 && size_t(node.parent) < i ? created[size_t(node.parent)] : parent;
        if (!under.IsValid()) under = parent;
        const CString name(node.name.c_str());
        X3DObject object;
        bool made = false;
        if (node.mesh >= 0 && size_t(node.mesh) < scene.meshes.size()) {
            const xf::Mesh& mesh = scene.meshes[size_t(node.mesh)];
            made = BuildMesh(mesh, name, under, object, notes);
            all = all && made;
            if (made && !node.materials.empty()) materials.Assign(object, node, mesh, notes);
        }
        if (!made && node.camera >= 0) made = MakeCamera(scene.cameras[size_t(node.camera)], name, under, object);
        if (!made && node.light >= 0) made = MakeLight(scene.lights[size_t(node.light)], name, under, object);
        if (!made) {
            Null null;
            if (under.AddNull(name, null) != CStatus::OK) { notes.push_back(node.name + L": could not be made"); all = false; continue; }
            object = null;
        }
        WriteTransform(node, object);
        created[i] = object;
    }
    // envelopes bind in the file's bound pose, so they come before the animation moves anything
    for (size_t k = 0; k < scene.nodes.size(); ++k)
        if (scene.nodes[k].mesh >= 0 && created[k].IsValid())
            BuildDeformers(scene, scene.nodes[k], scene.meshes[size_t(scene.nodes[k].mesh)], created, created[k], notes);
    for (size_t k = 0; k < scene.nodes.size(); ++k)
        if (created[k].IsValid()) WriteAnimationOf(scene.nodes[k], scene, created[k], notes);
    return all;
}
