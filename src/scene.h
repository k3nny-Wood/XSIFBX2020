// What travels between Softimage and the file format: a hierarchy of nodes and their polygon meshes. Nothing here depends
// on Softimage or on the FBX SDK.
#pragma once
#include <string>
#include <vector>

namespace xf {

// A corner is one polygon's use of a vertex. Corners are listed polygon by polygon, each in the polygon's order, and the
// edge "of" a corner runs from it to the next corner of the same polygon.
struct Layer {   // values given per corner: a UV set (3 numbers) or a colour set (4)
    std::wstring name;
    std::vector<float> values;
};

struct Mesh {
    std::vector<double> positions;       // 3 per vertex, in the node's own space
    std::vector<int> polygonSizes;
    std::vector<int> cornerVertices;
    std::vector<float> normals;          // 3 per corner; empty: none given
    bool userNormals = false;            // the normals were set by hand or imported, and must be kept as they are
    std::vector<unsigned char> hard;     // 1 per corner: its edge is hard
    std::vector<float> creases;          // 1 per corner: its edge's crease value
    std::vector<Layer> uvs, colours;
};

enum class RotationOrder { XYZ, XZY, YXZ, YZX, ZXY, ZYX };   // as Softimage numbers them

struct Node {
    std::wstring name;
    int parent = -1;                     // index into Scene::nodes; parents come before their children
    double translation[3] = {0, 0, 0};
    double rotation[3] = {0, 0, 0};      // degrees
    RotationOrder rotationOrder = RotationOrder::XYZ;
    double scale[3] = {1, 1, 1};
    bool softimageScaling = true;       // the parent's scale reaches this node without shearing it
    int mesh = -1;                       // index into Scene::meshes; -1: a plain node
};

struct Scene {
    double centimetresPerUnit = 10.0;    // Softimage's unit
    std::vector<Node> nodes;
    std::vector<Mesh> meshes;
};

// What differs between two scenes, one line each (at most `limit` lines); empty: they match within `tolerance`.
std::vector<std::wstring> Differences(const Scene& a, const Scene& b, double tolerance = 1e-4, size_t limit = 20);

}  // namespace xf
