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
#include <xsi_math.h>
#include <xsi_meshbuilder.h>
#include <xsi_model.h>
#include <xsi_null.h>
#include <xsi_polygonmesh.h>
#include <xsi_primitive.h>
#include <algorithm>
#include <cfloat>
#include <map>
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
    // (Softimage's matrices are for row vectors: the exchange form's are their transposes)
    const MATH::CMatrix4 global = object.GetKinematics().GetGlobal().GetTransform().GetMatrix4();
    for (short i = 0; i < 4; ++i)
        for (short j = 0; j < 4; ++j) node.world.m[i][j] = global.GetValue(j, i);
    node.hasWorld = true;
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

// An instance of a model, under the given parent.
bool MakeInstance(const X3DObject& model, const CString& name, X3DObject& parent, X3DObject& instance) {
    // (from a script: the command hands back what it made only there)
    const wchar_t* const code = LR"vbs(
Function XfInstance(xfModel)
    Set xfMade = Application.Instantiate(xfModel)
    XfInstance = xfMade(0).FullName
End Function
)vbs";
    if (Model(model.GetRef()).GetModelKind() != siModelKind_Regular || model.GetType() != L"#model") return false;
    CValueArray arguments;
    arguments.Add(CValue(model.GetFullName()));
    CValue result;
    if (Application().ExecuteScriptProcedure(CString(code), L"VBScript", L"XfInstance", arguments, result) != CStatus::OK) return false;
    CRef found;
    found.Set(CString(result));
    instance = X3DObject(found);
    if (!instance.IsValid()) return false;
    CRefArray moved;
    moved.Add(instance.GetRef());
    const X3DObject now(instance.GetParent());
    if (!now.IsValid() || now.GetObjectID() != parent.GetObjectID()) parent.AddChild(moved);
    instance.PutName(name);
    return true;
}

}  // namespace

void ReadScene(const std::vector<X3DObject>& roots, xf::Scene& scene, std::vector<std::wstring>& notes, bool animation) {
    ReadTimeline(scene);
    // An instance shows its model's objects, so one object may be listed once for itself and once per instance showing
    // it. `context` tells these apart: -1, or the node of the nearest instance above.
    std::set<std::pair<int, ULONG>> seen;
    std::vector<X3DObject> objects;
    std::vector<int> contexts;
    std::map<ULONG, std::pair<int, std::vector<int>>> meshes;   // object -> its mesh and material slots
    std::vector<std::pair<int, ULONG>> instances;               // node -> its model's object
    MaterialReader materials;
    struct Item { X3DObject object; int parent; int context; std::vector<ULONG> showing; };   // showing: the models being copied
    std::vector<Item> stack;
    for (size_t i = roots.size(); i-- > 0;) stack.push_back({roots[i], -1, -1, {}});
    while (!stack.empty()) {
        const Item item = stack.back();
        stack.pop_back();
        if (!item.object.IsValid() || !seen.insert({item.context, item.object.GetObjectID()}).second) continue;
        if (item.object.GetType() == L"Texture Support") continue;   // only Softimage knows these projection helpers
        xf::Node node;
        node.name = Text(item.object.GetName());
        node.parent = item.parent;
        node.instanced = item.context >= 0;
        ReadTransform(item.object, node);
        const CString type = item.object.GetType();
        node.joint = type == L"root" || type == L"bone" || type == L"eff";
        if (type == L"polymsh") {
            // a mesh without envelope or shapes is the same wherever an instance shows it
            const auto known = meshes.find(item.object.GetObjectID());
            if (known != meshes.end()) {
                node.mesh = known->second.first;
                node.materials = known->second.second;
            } else {
                xf::Mesh mesh;
                if (ReadMesh(item.object, mesh, materials, scene, node.materials, notes)) {
                    node.mesh = int(scene.meshes.size());
                    scene.meshes.push_back(std::move(mesh));
                    if (!HasDeformers(item.object)) meshes[item.object.GetObjectID()] = {node.mesh, node.materials};
                }
            }
        } else if (type == L"camera") {
            ReadCameraObject(item.object, scene, node);
        } else if (type == L"light") {
            ReadLightObject(item.object, scene, node);
        } else if (type != L"null" && type != L"#model" && type != L"CameraRoot" && type != L"CameraInterest" && !node.joint) {
            notes.push_back(node.name + L": a " + Text(type) + L" is passed on as a plain node");
        }
        if (animation) SampleObject(item.object, scene, node);
        objects.push_back(item.object);
        contexts.push_back(item.context);
        const int index = int(scene.nodes.size());
        scene.nodes.push_back(std::move(node));
        auto push = [&](const CRefArray& children, int context, const std::vector<ULONG>& showing) {
            for (LONG i = children.GetCount(); i-- > 0;) {
                const X3DObject child(children[i]);
                if (child.IsValid()) stack.push_back({child, index, context, showing});
            }
        };
        // (pushed first, so listed after the model's copies) the object's own children
        push(item.object.GetChildren(), item.context, item.showing);
        if (type == L"#model") {
            const Model instance(item.object.GetRef());
            if (instance.GetModelKind() == siModelKind_Instance) {
                const Model master = instance.GetInstanceMaster();
                if (!master.IsValid()) notes.push_back(Text(item.object.GetName()) + L": the model this instance copies is missing");
                else if (std::find(item.showing.begin(), item.showing.end(), master.GetObjectID()) == item.showing.end()) {
                    instances.push_back({index, master.GetObjectID()});
                    std::vector<ULONG> showing = item.showing;
                    showing.push_back(master.GetObjectID());
                    push(X3DObject(master.GetRef()).GetChildren(), index, showing);
                }
            }
        }
    }
    // models that travel along with their instances are noted, so that an import can make instances again
    for (const auto& instance : instances)
        for (size_t i = 0; i < objects.size(); ++i)
            if (contexts[i] < 0 && objects[i].GetObjectID() == instance.second) {
                scene.nodes[size_t(instance.first)].instanceOf = int(i);
                scene.nodes[i].model = true;
                break;
            }
    // once every node is known: chains and neutral poses from world transforms, then envelopes and shapes
    for (size_t i = 0; i < scene.nodes.size(); ++i) ReadFromWorld(objects[i], scene, scene.nodes[i], animation);
    std::set<int> done;
    for (size_t i = 0; i < scene.nodes.size(); ++i)
        if (scene.nodes[i].mesh >= 0 && done.insert(scene.nodes[i].mesh).second)
            ReadDeformers(objects[i], objects, contexts, contexts[i], scene, scene.meshes[size_t(scene.nodes[i].mesh)], animation, notes);
}

bool BuildScene(const xf::Scene& scene, X3DObject parent, std::vector<X3DObject>& created, std::vector<std::wstring>& notes, int materialType) {
    const size_t count = scene.nodes.size();
    created.assign(count, X3DObject());
    bool all = true;
    if (scene.Animated()) WriteTimeline(scene);   // first: keys are placed by the frame rate in force
    MaterialBuilder materials(scene, materialType);

    // What becomes of each node. A Softimage instance brings its model's objects with it, so the copies listed under it
    // are not made. Other objects sharing a mesh become instances too: the first is made a model holding the mesh, and
    // the rest instance that model. (Only objects without children: those would turn up in every instance.)
    std::vector<char> shown(count, 0), parents(count, 0);
    std::vector<int> instanceOf(count, -1);
    std::vector<char> holder(count, 0);
    for (size_t i = 0; i < count; ++i) {
        const xf::Node& node = scene.nodes[i];
        const int up = node.parent >= 0 && size_t(node.parent) < i ? node.parent : -1;
        if (up >= 0) {
            parents[size_t(up)] = 1;
            shown[i] = shown[size_t(up)] || (node.instanced && scene.nodes[size_t(up)].instanceOf >= 0);
        }
        instanceOf[i] = node.instanceOf;
    }
    std::map<std::pair<int, std::vector<int>>, std::vector<size_t>> sharing;
    for (size_t i = 0; i < count; ++i) {
        const xf::Node& node = scene.nodes[i];
        if (shown[i] || parents[i] || node.mesh < 0 || size_t(node.mesh) >= scene.meshes.size()) continue;
        const xf::Mesh& mesh = scene.meshes[size_t(node.mesh)];
        if (mesh.bones.empty() && mesh.shapes.empty()) sharing[{node.mesh, node.materials}].push_back(i);
    }
    for (const auto& group : sharing) {
        if (group.second.size() < 2) continue;
        holder[group.second[0]] = 1;
        for (size_t k = 1; k < group.second.size(); ++k) instanceOf[group.second[k]] = int(group.second[0]);
    }
    // an instance can be made once its model is complete
    std::vector<char> done(count, 0);
    auto complete = [&](int model) {
        std::vector<char> in(count, 0);
        for (size_t i = size_t(model); i < count; ++i) {
            const int up = scene.nodes[i].parent;
            in[i] = int(i) == model || (up >= 0 && size_t(up) < i && in[size_t(up)]);
            if (in[i] && !shown[i] && !done[i]) return false;
        }
        return true;
    };

    std::vector<X3DObject> geometry(count);   // the mesh object of a node that has one: not always the node's object
    for (bool moved = true; moved;) {
        moved = false;
        for (size_t i = 0; i < count; ++i) {
            const xf::Node& node = scene.nodes[i];
            const int up = node.parent >= 0 && size_t(node.parent) < i ? node.parent : -1;
            if (done[i] || shown[i] || (up >= 0 && !done[size_t(up)])) continue;
            const int source = instanceOf[i];
            if (source >= 0 && size_t(source) < count && !complete(source)) continue;
            done[i] = 1;
            moved = true;
            X3DObject under = up >= 0 ? created[size_t(up)] : parent;
            if (!under.IsValid()) under = parent;
            const CString name(node.name.c_str());
            X3DObject object;
            bool made = false;
            if (source >= 0 && size_t(source) < count && created[size_t(source)].IsValid()) {
                made = MakeInstance(created[size_t(source)], name, under, object);
                if (!made) notes.push_back(node.name + L": the instance could not be made");
            }
            if (!made && (node.model || holder[i])) {
                Model model;
                made = under.AddModel(CRefArray(), name, model) == CStatus::OK;
                if (made) object = X3DObject(model.GetRef());
            }
            if ((!made || holder[i]) && source < 0 && node.mesh >= 0 && size_t(node.mesh) < scene.meshes.size()) {
                const xf::Mesh& mesh = scene.meshes[size_t(node.mesh)];
                X3DObject inside = holder[i] && made ? object : under, built;
                const bool ok = BuildMesh(mesh, name, inside, built, notes);
                all = all && ok;
                if (ok) {
                    geometry[i] = built;
                    if (!node.materials.empty()) materials.Assign(built, node, mesh, notes);
                    if (!holder[i]) { object = built; made = true; }
                }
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
    }
    for (size_t i = 0; i < count; ++i)
        if (!done[i] && !shown[i]) { notes.push_back(scene.nodes[i].name + L": could not be placed among the instances"); all = false; }
    // envelopes bind in the file's bound pose, so they come before the animation moves anything
    for (size_t k = 0; k < count; ++k)
        if (scene.nodes[k].mesh >= 0 && geometry[k].IsValid())
            BuildDeformers(scene, scene.nodes[k], scene.meshes[size_t(scene.nodes[k].mesh)], created, geometry[k], notes);
    for (size_t k = 0; k < count; ++k)
        if (created[k].IsValid()) WriteAnimationOf(scene.nodes[k], scene, created[k], notes);
    return all;
}
