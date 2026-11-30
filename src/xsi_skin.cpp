#include "xsi_skin.h"
#include <xsi_application.h>
#include <xsi_cluster.h>
#include <xsi_clusterproperty.h>
#include <xsi_clusterpropertybuilder.h>
#include <xsi_envelope.h>
#include <xsi_envelopeweight.h>
#include <xsi_fcurve.h>
#include <xsi_parameter.h>
#include <xsi_siobject.h>
#include <xsi_time.h>
#include <locale.h>
#include <xsi_geometryaccessor.h>
#include <xsi_kinematics.h>
#include <xsi_kinematicstate.h>
#include <xsi_math.h>
#include <xsi_model.h>
#include <xsi_polygonmesh.h>
#include <xsi_primitive.h>
#include <xsi_statickinematicstate.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <map>

using namespace XSI;

namespace {

// Softimage's matrices are for row vectors: the exchange form's are their transposes.
xf::Matrix From(const MATH::CTransformation& transform) {
    const MATH::CMatrix4 in = transform.GetMatrix4();
    xf::Matrix out;
    for (short i = 0; i < 4; ++i)
        for (short j = 0; j < 4; ++j) out.m[i][j] = in.GetValue(j, i);
    return out;
}

MATH::CTransformation To(const xf::Matrix& in) {
    MATH::CMatrix4 m;
    for (short i = 0; i < 4; ++i)
        for (short j = 0; j < 4; ++j) m.SetValue(j, i, in.m[i][j]);
    MATH::CTransformation out;
    out.SetMatrix4(m);
    return out;
}

xf::Matrix World(const X3DObject& object, double frame) { return From(object.GetKinematics().GetGlobal().GetTransform(frame)); }

bool NeutralPosed(const X3DObject& object) {
    const KinematicState local = object.GetKinematics().GetLocal();
    const wchar_t* const names[9] = {L"nposx", L"nposy", L"nposz", L"nrotx", L"nroty", L"nrotz", L"nsclx", L"nscly", L"nsclz"};
    for (int i = 0; i < 9; ++i) {
        const CValue v = local.GetParameterValue(names[i]);
        if (!v.IsEmpty() && std::fabs(double(v) - (i < 6 ? 0.0 : 1.0)) > 1e-9) return true;
    }
    return false;
}

// The shape key properties of a mesh, without the one Softimage keeps its own result in.
std::vector<ClusterProperty> ShapesOf(const X3DObject& object) {
    std::vector<ClusterProperty> shapes;
    const PolygonMesh mesh(object.GetActivePrimitive().GetGeometry(DBL_MAX, siConstructionModeModeling));
    if (!mesh.IsValid()) return shapes;
    const CRefArray properties = mesh.GetGeometryAccessor(siConstructionModeModeling, siCatmullClark, 0).GetShapeKeys();
    for (LONG i = 0; i < properties.GetCount(); ++i) {
        const ClusterProperty property(properties[i]);
        if (property.IsValid() && property.GetName() != L"ResultClusterKey") shapes.push_back(property);
    }
    return shapes;
}

// The weight of a shape's clips in the mixer, frame by frame, and where it stands now. Softimage keeps these in the
// mixer, which is reached through the scripting side.
bool MixerWeights(const ClusterProperty& shape, const X3DObject& object, const xf::Scene& scene, bool animation, xf::Shape& out) {
    const wchar_t* const code = LR"vbs(
' the clip that applies a shape, wherever the mixer nests it
Function XfClipOf(xfHolder, xfShape, xfDepth)
    Set XfClipOf = Nothing
    On Error Resume Next
    For Each xfTrack In xfHolder.Tracks
        For Each xfClip In xfTrack.Clips
            If xfClip.Type = "mixershapeclip" Then
                xfSource = ""
                xfSource = xfClip.Source.SourceItems(0).Source.FullName
                Err.Clear
                If xfSource = xfShape Then Set XfClipOf = xfClip : Exit Function
            ElseIf InStr(xfClip.Type, "Compound") > 0 And xfDepth < 6 Then
                Set xfFound = XfClipOf(xfClip, xfShape, xfDepth + 1)
                If Not xfFound Is Nothing Then Set XfClipOf = xfFound : Exit Function
            End If
        Next
    Next
End Function

' a clip lives in the mixer of a model the mesh is in, or in the scene's
Function XfWeights(xfShape, xfModels, xfFirst, xfLast)
    XfWeights = ""
    On Error Resume Next
    Set xfClip = Nothing
    For Each xfModel In Split(xfModels, "|")   ' the scene's entry is empty
        Set xfMixer = Nothing
        Set xfMixer = Application.Dictionary.GetObject(xfModel & "Mixer", False)
        Err.Clear
        If Not xfMixer Is Nothing Then Set xfClip = XfClipOf(xfMixer, xfShape, 0)
        If Not xfClip Is Nothing Then Exit For
    Next
    If xfClip Is Nothing Then Exit Function
    Set xfWeight = Application.Dictionary.GetObject(xfClip.FullName & ".actionclip.weight")
    XfWeights = CStr(xfWeight.Value)
    For xfFrame = xfFirst To xfLast
        XfWeights = XfWeights & ";" & CStr(xfWeight.Value(xfFrame))
    Next
End Function
)vbs";
    CValueArray arguments;
    arguments.Add(CValue(shape.GetFullName()));
    CString models;   // the models the mesh is in, nearest first, then the scene (which needs no prefix)
    const ULONG root = Application().GetActiveSceneRoot().GetObjectID();
    for (Model m = object.GetModel(); m.IsValid() && m.GetObjectID() != root; m = X3DObject(m.GetParent()).GetModel()) models += m.GetFullName() + L".|";
    models += L"|";   // (an empty last entry: the scene's own mixer)
    arguments.Add(CValue(models));
    arguments.Add(CValue(LONG(scene.firstFrame)));
    arguments.Add(CValue(LONG(animation ? scene.lastFrame : scene.firstFrame)));
    CValue result;
    if (Application().ExecuteScriptProcedure(CString(code), L"VBScript", L"XfWeights", arguments, result) != CStatus::OK) return false;
    std::wstring text = CString(result).GetWideString();
    if (text.empty()) return false;
    for (wchar_t& c : text) if (c == L',') c = L'.';
    static const _locale_t plain = _create_locale(LC_NUMERIC, "C");
    std::vector<double> values;
    for (size_t at = 0; at <= text.size();) {
        const size_t end = (std::min)(text.find(L';', at), text.size());
        values.push_back(_wtof_l(text.substr(at, end - at).c_str(), plain));
        at = end + 1;
    }
    out.weight = values[0];
    out.track.assign(values.begin() + 1, values.end());
    if (!xf::Varies(out.track, 1)) out.track.clear();
    return true;
}

}  // namespace

namespace {
void SetByPath(const CString& path, const CValue& value) {
    CValueArray arguments;
    arguments.Add(CValue(path));
    arguments.Add(value);
    CValue unused;
    Application().ExecuteCommand(L"SetValue", arguments, unused);
}
}

EnvelopeOff::EnvelopeOff(const X3DObject& object) {
    const CRefArray envelopes = object.GetEnvelopes();
    for (LONG i = 0; i < envelopes.GetCount(); ++i) {
        const Envelope envelope(envelopes[i]);
        const Parameter mute(envelope.GetParameters().GetItem(L"mute"));
        const CString path = envelope.GetFullName() + L".mute";
        if (mute.IsValid() && bool(mute.GetValue())) continue;
        SetByPath(path, CValue(true));
        muted_.Add(envelopes[i]);
    }
}

EnvelopeOff::~EnvelopeOff() {
    for (LONG i = 0; i < muted_.GetCount(); ++i) SetByPath(Envelope(muted_[i]).GetFullName() + L".mute", CValue(false));
}

bool HasDeformers(const X3DObject& object) { return object.GetEnvelopes().GetCount() > 0 || !ShapesOf(object).empty(); }

void ReadFromWorld(const X3DObject& object, const xf::Scene& scene, xf::Node& node, bool animation) {
    if (!node.joint && !NeutralPosed(object)) return;
    const X3DObject parent(object.GetParent());
    auto local = [&](double frame, double values[9]) {
        const xf::Matrix m = parent.IsValid() ? xf::Inverse(World(parent, frame)) * World(object, frame) : World(object, frame);
        xf::Decompose(m, node.rotationOrder, values, values + 3, values + 6);
    };
    double now[9];
    local(DBL_MAX, now);
    for (int i = 0; i < 3; ++i) { node.translation[i] = now[i]; node.rotation[i] = now[3 + i]; node.scale[i] = now[6 + i]; }
    node.track.clear();
    if (!animation || scene.Frames() < 2) return;
    node.track.resize(size_t(scene.Frames()) * 9);
    for (int f = 0; f < scene.Frames(); ++f) local(double(scene.firstFrame + f), &node.track[size_t(f) * 9]);
    xf::Unroll(node.track);
    if (!xf::Varies(node.track, 9)) node.track.clear();
}

void ReadDeformers(const X3DObject& object, const std::vector<X3DObject>& objects, const std::vector<int>& context, int own, xf::Scene& scene, xf::Mesh& mesh, bool animation, std::vector<std::wstring>& notes) {
    const std::wstring who = object.GetName().GetWideString();
    const size_t vertices = mesh.positions.size() / 3;

    for (const ClusterProperty& property : ShapesOf(object)) {
        xf::Shape shape;
        shape.name = property.GetName().GetWideString();
        // the property's elements are those of its cluster, in the cluster's order
        const Cluster cluster(property.GetParent());
        CLongArray points;
        if (cluster.IsValid()) points = cluster.GetElements().GetArray();
        const CClusterPropertyElementArray elements = property.GetElements();
        const CDoubleArray values = elements.GetArray();
        const LONG count = values.GetCount() / 3;
        for (LONG i = 0; i < count; ++i) {
            const LONG v = i < points.GetCount() ? points[i] : i;
            if (v < 0 || size_t(v) >= vertices) continue;
            const double x = values[i * 3], y = values[i * 3 + 1], z = values[i * 3 + 2];
            if (std::fabs(x) + std::fabs(y) + std::fabs(z) < 1e-7) continue;
            shape.vertices.push_back(int(v));
            shape.offsets.push_back(float(x)); shape.offsets.push_back(float(y)); shape.offsets.push_back(float(z));
        }
        MixerWeights(property, object, scene, animation && scene.Frames() > 1, shape);
        mesh.shapes.push_back(std::move(shape));
    }

    const CRefArray envelopes = object.GetEnvelopes();
    if (!envelopes.GetCount()) return;
    if (envelopes.GetCount() > 1) notes.push_back(who + L": only its first envelope is exported");
    const Envelope envelope(envelopes[0]);
    // the pose it was bound in: the reference pose where one is stored, else where things stand
    auto bound = [](const X3DObject& o) { return o.HasStaticKinematicState() ? From(o.GetStaticKinematicState().GetTransform()) : World(o, DBL_MAX); };
    mesh.bind = bound(object);
    const CLongArray points = CLongArray(envelope.GetElements(DBL_MAX).GetArray());
    const CRefArray deformers = envelope.GetDeformers();
    for (LONG d = 0; d < deformers.GetCount(); ++d) {
        const X3DObject deformer(deformers[d]);
        int index = -1;
        // an instance lists the same objects again: a mesh's skeleton is the one listed along with it
        for (size_t i = 0; i < objects.size(); ++i)
            if (objects[i].GetObjectID() == deformer.GetObjectID() && (index < 0 || context[i] == own)) {
                index = int(i);
                if (context[i] == own) break;
            }
        if (index < 0) { notes.push_back(who + L": the deformer " + deformer.GetName().GetWideString() + L" is not among the exported objects; select its skeleton too"); continue; }
        xf::Bone bone;
        bone.node = index;
        bone.bind = bound(deformer);
        const CDoubleArray weights = envelope.GetDeformerWeights(deformer, DBL_MAX);
        for (LONG i = 0; i < weights.GetCount(); ++i) {
            const LONG v = i < points.GetCount() ? points[i] : i;
            if (v >= 0 && size_t(v) < vertices && weights[i] > 1e-6) { bone.vertices.push_back(int(v)); bone.weights.push_back(float(weights[i] / 100.0)); }
        }
        scene.nodes[size_t(index)].joint = true;
        mesh.bones.push_back(std::move(bone));
    }
}

void BuildDeformers(const xf::Scene& scene, const xf::Node& node, const xf::Mesh& mesh, std::vector<X3DObject>& created, X3DObject& object, std::vector<std::wstring>& notes) {
    if (mesh.shapes.empty() && mesh.bones.empty()) return;
    const LONG vertices = LONG(mesh.positions.size() / 3);
    PolygonMesh geometry(object.GetActivePrimitive().GetGeometry());

    std::vector<std::pair<const xf::Shape*, CRef>> keys;
    for (const xf::Shape& shape : mesh.shapes) {
        CString name(shape.name.c_str()), cluster(L"Shape");
        CClusterPropertyBuilder builder = geometry.GetClusterPropertyBuilder();
        const CRef reference = builder.AddShapeKey(siShapeObjectReferenceMode, name, cluster);
        ClusterProperty property(reference);
        std::vector<float> values(size_t(vertices) * 3, 0.0f);
        for (size_t i = 0; i < shape.vertices.size(); ++i)
            if (shape.vertices[i] >= 0 && shape.vertices[i] < vertices)
                for (int k = 0; k < 3; ++k) values[size_t(shape.vertices[i]) * 3 + k] = shape.offsets[i * 3 + k];
        if (!property.IsValid() || property.SetValues(values.data(), vertices) != CStatus::OK) { notes.push_back(node.name + L": the shape " + shape.name + L" could not be made"); continue; }
        keys.push_back({&shape, reference});
    }
    // the envelope first: binding one afterwards takes away what a shape's clip does
    auto bind = [&]() {
        if (mesh.bones.empty()) return;
        // stand everything as it was bound, parents before children, bind, and put the local values back
        std::map<int, xf::Matrix> binds;
        for (const xf::Bone& bone : mesh.bones) if (bone.node >= 0 && size_t(bone.node) < created.size() && created[size_t(bone.node)].IsValid()) binds[bone.node] = bone.bind;
        if (binds.empty()) return;
        auto put = [](X3DObject& o, const xf::Matrix& m) {
            KinematicState global = o.GetKinematics().GetGlobal();
            global.PutTransform(To(m));
        };
        std::vector<std::pair<int, MATH::CTransformation>> before;
        for (const auto& b : binds) before.push_back({b.first, created[size_t(b.first)].GetKinematics().GetLocal().GetTransform()});
        const MATH::CTransformation meshBefore = object.GetKinematics().GetLocal().GetTransform();
        for (const auto& b : binds) put(created[size_t(b.first)], b.second);
        put(object, mesh.bind);

        CRefArray deformers;
        std::vector<const xf::Bone*> used;
        for (const xf::Bone& bone : mesh.bones)
            if (binds.count(bone.node)) { deformers.Add(created[size_t(bone.node)].GetRef()); used.push_back(&bone); }
        CClusterPropertyBuilder builder = geometry.GetClusterPropertyBuilder();
        EnvelopeWeight weights(builder.AddEnvelopeWeight(deformers));
        bool ok = weights.IsValid();
        // all of them in one go, per vertex and deformer, so that nothing is shared out again in between
        if (ok) {
            for (size_t d = 0; ok && d < used.size(); ++d) {
                std::vector<float> values(size_t(vertices), 0.0f);
                for (size_t i = 0; i < used[d]->vertices.size(); ++i)
                    if (used[d]->vertices[i] >= 0 && used[d]->vertices[i] < vertices) values[size_t(used[d]->vertices[i])] = used[d]->weights[i] * 100.0f;
                ok = weights.SetValues(deformers[LONG(d)], values.data(), vertices) == CStatus::OK;
            }
        }
        if (!ok) notes.push_back(node.name + L": its envelope could not be made");

        // the local values come back; the envelope keeps the pose it was given as its reference
        for (auto& b : before) created[size_t(b.first)].GetKinematics().GetLocal().PutTransform(b.second);
        object.GetKinematics().GetLocal().PutTransform(meshBefore);
    };
    bind();

    for (const auto& key : keys) {
        const xf::Shape& shape = *key.first;
        const CRef reference = key.second;
        // a clip in the mixer applies it; its weight carries the value and the animation. (Made from a script: called as a
        // command, a second shape's clip takes the first one's place.)
        const wchar_t* const apply = LR"vbs(
Function XfApply(xfKey, xfStart, xfLength)
    Set xfClip = Application.ApplyShapeKey(xfKey, , , xfStart, xfLength)
    XfApply = xfClip.FullName
End Function
)vbs";
        CValueArray arguments;
        arguments.Add(CValue(SIObject(reference).GetFullName()));
        arguments.Add(CValue(LONG(scene.firstFrame)));
        arguments.Add(CValue(LONG((std::max)(scene.Frames(), 1))));
        CValue clip;
        if (Application().ExecuteScriptProcedure(CString(apply), L"VBScript", L"XfApply", arguments, clip) != CStatus::OK) {
            notes.push_back(node.name + L": the shape " + shape.name + L" could not be applied");
            continue;
        }
        CRef found;
        found.Set(CString(clip) + L".actionclip.weight");
        Parameter weight(found);
        if (!weight.IsValid()) { notes.push_back(node.name + L": the weight of shape " + shape.name + L" could not be set"); continue; }
        // always as a curve (a constant one for a fixed weight): a value merely set on a new clip does not hold
        std::vector<double> track = shape.track;
        if (track.empty()) track.assign(size_t((std::max)(scene.Frames(), 2)), shape.weight);
        FCurve curve;
        if (weight.AddFCurve(siStandardFCurve, curve) == CStatus::OK) {
            CTimeArray times;
            CValueArray keys;
            for (size_t f = 0; f < track.size(); ++f) { times.Add(CTime(double(scene.firstFrame + int(f)))); keys.Add(CValue(track[f])); }
            curve.SetKeys(times, keys);
        }
    }
}
