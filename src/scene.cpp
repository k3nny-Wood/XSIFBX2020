#include "scene.h"
#include <cmath>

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
        if (x.softimageScaling != y.softimageScaling) r.Add(n + L": the way the parent's scale is passed on differs");
        r.Values(n + L" translation", std::vector<double>(x.translation, x.translation + 3), std::vector<double>(y.translation, y.translation + 3));
        r.Values(n + L" rotation", std::vector<double>(x.rotation, x.rotation + 3), std::vector<double>(y.rotation, y.rotation + 3));
        r.Values(n + L" scale", std::vector<double>(x.scale, x.scale + 3), std::vector<double>(y.scale, y.scale + 3));
        if ((x.mesh < 0) != (y.mesh < 0)) { r.Add(n + L": only one of the two has a mesh"); continue; }
        if (x.mesh < 0) continue;
        const Mesh& p = a.meshes[size_t(x.mesh)];
        const Mesh& q = b.meshes[size_t(y.mesh)];
        r.Values(n + L" positions", p.positions, q.positions);
        r.Values(n + L" polygon sizes", p.polygonSizes, q.polygonSizes);
        r.Values(n + L" corners", p.cornerVertices, q.cornerVertices);
        if (p.userNormals != q.userNormals) r.Add(n + L": only one of the two has user normals");
        r.Values(n + L" normals", p.normals, q.normals);
        r.Values(n + L" hard edges", p.hard, q.hard);
        r.Values(n + L" creases", p.creases, q.creases);
        r.Layers(n + L" UV", p.uvs, q.uvs);
        r.Layers(n + L" colour", p.colours, q.colours);
    }
    return lines;
}

}  // namespace xf
