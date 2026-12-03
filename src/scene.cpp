#include "scene.h"
#include <cmath>
#include <algorithm>
#include <cwchar>
#include <map>

namespace xf {
namespace {

struct Report {
    std::vector<std::wstring>& lines;
    size_t limit;
    double tolerance;
    void Add(const std::wstring& text) { if (lines.size() < limit) lines.push_back(text); }
    template <class T> void Values(const std::wstring& what, const std::vector<T>& a, const std::vector<T>& b) {
        if (a.size() != b.size()) { Add(what + L": " + std::to_wstring(a.size()) + L" values, then " + std::to_wstring(b.size())); return; }
        size_t differ = 0, first = 0;
        for (size_t i = 0; i < a.size(); ++i)
            if (std::fabs(double(a[i]) - double(b[i])) > tolerance) { if (!differ) first = i; ++differ; }
        if (differ) Add(what + L": " + std::to_wstring(differ) + L" of " + std::to_wstring(a.size()) + L" values differ, the first at " + std::to_wstring(first) + L" (" +
                        std::to_wstring(double(a[first])) + L", then " + std::to_wstring(double(b[first])) + L")");
    }
    void Layers(const std::wstring& what, const std::vector<Layer>& a, const std::vector<Layer>& b) {
        if (a.size() != b.size()) { Add(what + L": " + std::to_wstring(a.size()) + L" sets, then " + std::to_wstring(b.size())); return; }
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i].name != b[i].name) Add(what + L" set " + std::to_wstring(i) + L": named " + a[i].name + L", then " + b[i].name);
            Values(what + L" " + a[i].name, a[i].values, b[i].values);
        }
    }
};

}  // namespace

const char* const kMapNames[MapCount] = {"BaseColour", "Metallic", "Roughness", "Glossiness", "Specular", "Normal", "Bump", "Displacement",
                                          "Opacity", "Emission", "Occlusion", "Transmission", "Packed"};

Matrix operator*(const Matrix& a, const Matrix& b) {
    Matrix r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
    return r;
}

Matrix Inverse(const Matrix& s) {
    const double (*a)[4] = s.m;
    Matrix r;
    const double d = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    if (std::fabs(d) < 1e-30) return r;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            const int p = (j + 1) % 3, q = (j + 2) % 3, u = (i + 1) % 3, v = (i + 2) % 3;
            r.m[i][j] = (a[p][u] * a[q][v] - a[p][v] * a[q][u]) / d;
        }
    for (int i = 0; i < 3; ++i) r.m[i][3] = -(r.m[i][0] * a[0][3] + r.m[i][1] * a[1][3] + r.m[i][2] * a[2][3]);
    return r;
}

namespace {
// The axes of an order, the one applied first first, and whether they follow each other as x, y, z do.
void Axes(RotationOrder order, int& i, int& j, int& k, double& sign) {
    static const int kAxes[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    i = kAxes[int(order)][0]; j = kAxes[int(order)][1]; k = kAxes[int(order)][2];
    sign = j == (i + 1) % 3 ? 1.0 : -1.0;
}
constexpr double kRadians = 3.14159265358979323846 / 180.0;
}  // namespace

Matrix Compose(const double translation[3], const double rotation[3], RotationOrder order, const double scale[3]) {
    int axis[3];
    double sign;
    Axes(order, axis[0], axis[1], axis[2], sign);
    Matrix r;
    for (int n = 0; n < 3; ++n) {
        const int a = axis[n], u = (a + 1) % 3, v = (a + 2) % 3;
        const double c = std::cos(rotation[a] * kRadians), s = std::sin(rotation[a] * kRadians);
        Matrix turn;
        turn.m[u][u] = c; turn.m[u][v] = -s; turn.m[v][u] = s; turn.m[v][v] = c;
        r = turn * r;
    }
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) r.m[i][j] *= scale[j];
        r.m[i][3] = translation[i];
    }
    return r;
}

void Decompose(const Matrix& m, RotationOrder order, double translation[3], double rotation[3], double scale[3]) {
    double r[3][3];
    for (int j = 0; j < 3; ++j) {
        translation[j] = m.m[j][3];
        scale[j] = std::sqrt(m.m[0][j] * m.m[0][j] + m.m[1][j] * m.m[1][j] + m.m[2][j] * m.m[2][j]);
    }
    const double d = m.m[0][0] * (m.m[1][1] * m.m[2][2] - m.m[1][2] * m.m[2][1]) - m.m[0][1] * (m.m[1][0] * m.m[2][2] - m.m[1][2] * m.m[2][0]) +
                     m.m[0][2] * (m.m[1][0] * m.m[2][1] - m.m[1][1] * m.m[2][0]);
    if (d < 0) scale[0] = -scale[0];   // a mirrored transform: the x axis takes the sign
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r[i][j] = scale[j] != 0 ? m.m[i][j] / scale[j] : (i == j ? 1.0 : 0.0);
    int i, j, k;
    double s;
    Axes(order, i, j, k, s);
    const double middle = (std::max)(-1.0, (std::min)(1.0, -s * r[k][i]));
    rotation[j] = std::asin(middle) / kRadians;
    if (std::fabs(middle) < 1.0 - 1e-9) {
        rotation[i] = std::atan2(s * r[k][j], r[k][k]) / kRadians;
        rotation[k] = std::atan2(s * r[j][i], r[i][i]) / kRadians;
    } else {   // the first and last axes coincide: the first takes it all
        rotation[i] = std::atan2(-s * r[j][k], r[j][j]) / kRadians;
        rotation[k] = 0.0;
    }
}

void Unroll(std::vector<double>& track) {
    for (size_t i = 9; i < track.size(); ++i) {
        if (i % 9 < 3 || i % 9 > 5) continue;
        // a step of exactly half a turn stays as it is, so that doing this twice changes nothing
        const double turns = (track[i - 9] - track[i]) / 360.0;
        track[i] += 360.0 * (turns < 0 ? -std::floor(-turns + 0.5 - 1e-7) : std::floor(turns + 0.5 - 1e-7));
    }
}

bool Varies(const std::vector<double>& track, int width, double tolerance) {
    for (size_t i = size_t(width); i < track.size(); ++i)
        if (std::fabs(track[i] - track[i - width]) > tolerance) return true;
    return false;
}

std::vector<std::wstring> Differences(const Scene& a, const Scene& b, double tolerance, size_t limit) {
    std::vector<std::wstring> lines;
    Report r{lines, limit, tolerance};
    if (a.nodes.size() != b.nodes.size()) {
        r.Add(std::to_wstring(a.nodes.size()) + L" nodes, then " + std::to_wstring(b.nodes.size()));
        return lines;
    }
    for (size_t i = 0; i < a.nodes.size(); ++i) {
        const Node& x = a.nodes[i];
        const Node& y = b.nodes[i];
        const std::wstring n = x.name;
        if (x.parent != y.parent) r.Add(n + L": parent " + std::to_wstring(x.parent) + L", then " + std::to_wstring(y.parent));
        if (x.rotationOrder != y.rotationOrder) r.Add(n + L": rotation order differs");
        if (x.model != y.model || x.instanceOf != y.instanceOf || x.instanced != y.instanced) r.Add(n + L": the way it is instanced differs");
        if (x.softimageScaling != y.softimageScaling) r.Add(n + L": the way the parent's scale is passed on differs");
        r.Values(n + L" translation", std::vector<double>(x.translation, x.translation + 3), std::vector<double>(y.translation, y.translation + 3));
        r.Values(n + L" rotation", std::vector<double>(x.rotation, x.rotation + 3), std::vector<double>(y.rotation, y.rotation + 3));
        r.Values(n + L" scale", std::vector<double>(x.scale, x.scale + 3), std::vector<double>(y.scale, y.scale + 3));
        r.Values(n + L" animation", x.track, y.track);
        r.Values(n + L" field of view animation", x.fieldOfView, y.fieldOfView);
        r.Values(n + L" intensity animation", x.intensity, y.intensity);
        if ((x.camera < 0) != (y.camera < 0)) r.Add(n + L": only one of the two is a camera");
        else if (x.camera >= 0) {
            auto values = [](const Camera& k) { return std::vector<double>{k.orthographic ? 1.0 : 0.0, k.fieldOfView, k.aspect, k.nearPlane, k.farPlane, k.orthoHeight}; };
            r.Values(n + L" camera", values(a.cameras[size_t(x.camera)]), values(b.cameras[size_t(y.camera)]));
        }
        if ((x.light < 0) != (y.light < 0)) r.Add(n + L": only one of the two is a light");
        else if (x.light >= 0) {
            auto values = [](const Light& k) { return std::vector<double>{double(int(k.type)), k.colour[0], k.colour[1], k.colour[2], k.intensity, k.type == LightType::Spot ? k.cone : 0.0}; };
            r.Values(n + L" light", values(a.lights[size_t(x.light)]), values(b.lights[size_t(y.light)]));
        }
        if ((x.mesh < 0) != (y.mesh < 0)) { r.Add(n + L": only one of the two has a mesh"); continue; }
        if (x.mesh < 0) continue;
        if (x.materials.size() != y.materials.size()) r.Add(n + L": " + std::to_wstring(x.materials.size()) + L" materials, then " + std::to_wstring(y.materials.size()));
        for (size_t k = 0; k < x.materials.size() && k < y.materials.size(); ++k) {
            const Material& m = a.materials[size_t(x.materials[k])];
            const Material& o = b.materials[size_t(y.materials[k])];
            const std::wstring w = n + L" material " + m.name;
            auto values = [](const Material& s) { return std::vector<float>{s.colour[0], s.colour[1], s.colour[2], s.emission[0], s.emission[1], s.emission[2],
                                                                           s.metallic, s.roughness, s.specular, s.opacity, s.transmission, s.ior}; };
            r.Values(w + L" values", values(m), values(o));
            for (int i = 0; i < MapCount; ++i)
                if (_wcsicmp(m.maps[i].c_str(), o.maps[i].c_str())) r.Add(w + L" map " + std::to_wstring(i) + L": " + m.maps[i] + L", then " + o.maps[i]);
        }
        const Mesh& p = a.meshes[size_t(x.mesh)];
        const Mesh& q = b.meshes[size_t(y.mesh)];
        r.Values(n + L" positions", p.positions, q.positions);
        r.Values(n + L" polygon sizes", p.polygonSizes, q.polygonSizes);
        r.Values(n + L" corners", p.cornerVertices, q.cornerVertices);
        if (p.userNormals != q.userNormals) r.Add(n + L": only one of the two has user normals");
        r.Values(n + L" normals", p.normals, q.normals);
        r.Values(n + L" hard edges", p.hard, q.hard);
        r.Values(n + L" creases", p.creases, q.creases);
        r.Values(n + L" polygon materials", p.polygonMaterials, q.polygonMaterials);
        r.Values(n + L" vertex creases", p.vertexCreases, q.vertexCreases);
        // bones are compared by what they do to each vertex, whatever order they are listed in
        if (p.bones.size() != q.bones.size()) r.Add(n + L": " + std::to_wstring(p.bones.size()) + L" bones, then " + std::to_wstring(q.bones.size()));
        else if (!p.bones.empty()) {
            auto table = [&](const Mesh& mesh, const Scene& scene) {
                std::map<std::wstring, std::vector<double>> out;
                for (const Bone& bone : mesh.bones) {
                    std::vector<double>& row = out[scene.nodes[size_t(bone.node)].name];
                    row.assign(mesh.positions.size() / 3 + 16, 0.0);
                    for (size_t v = 0; v < bone.vertices.size(); ++v) row[size_t(bone.vertices[v])] = bone.weights[v];
                    for (int e = 0; e < 16; ++e) row[mesh.positions.size() / 3 + e] = bone.bind.m[e / 4][e % 4];
                }
                return out;
            };
            const auto first = table(p, a), second = table(q, b);
            auto o = second.begin();
            for (auto it = first.begin(); it != first.end() && o != second.end(); ++it, ++o) r.Values(n + L" weights and bind pose of " + it->first, it->second, o->second);
            r.Values(n + L" bind pose", std::vector<double>(&p.bind.m[0][0], &p.bind.m[0][0] + 16), std::vector<double>(&q.bind.m[0][0], &q.bind.m[0][0] + 16));
        }
        if (p.shapes.size() != q.shapes.size()) r.Add(n + L": " + std::to_wstring(p.shapes.size()) + L" shapes, then " + std::to_wstring(q.shapes.size()));
        for (size_t k = 0; k < p.shapes.size() && k < q.shapes.size(); ++k) {
            auto full = [&](const Shape& s, size_t vertices) {
                std::vector<double> out(vertices * 3, 0.0);
                for (size_t v = 0; v < s.vertices.size(); ++v) for (int e = 0; e < 3; ++e) out[size_t(s.vertices[v]) * 3 + e] = s.offsets[v * 3 + e];
                return out;
            };
            r.Values(n + L" shape " + p.shapes[k].name, full(p.shapes[k], p.positions.size() / 3), full(q.shapes[k], q.positions.size() / 3));
            r.Values(n + L" weights of shape " + p.shapes[k].name, p.shapes[k].track, q.shapes[k].track);
        }
        r.Layers(n + L" UV", p.uvs, q.uvs);
        r.Layers(n + L" colour", p.colours, q.colours);
    }
    return lines;
}

}  // namespace xf
