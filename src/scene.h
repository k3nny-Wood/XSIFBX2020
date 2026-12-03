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

// A 4 x 4 transform for column vectors: points are moved by M * p.
struct Matrix {
    double m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
};

struct Bone {   // a node that carries some of a mesh's vertices along
    int node = -1;
    std::vector<int> vertices;
    std::vector<float> weights;          // 0 to 1, one per listed vertex
    Matrix bind;                         // the node's world transform when it was bound
};

struct Shape {   // a shape key: where some vertices go at weight 1
    std::wstring name;
    std::vector<int> vertices;
    std::vector<float> offsets;          // 3 per listed vertex, from the base shape, in the mesh's own space
    double weight = 0.0;                 // 0 to 1
    std::vector<double> track;           // per frame of the scene; empty: `weight` holds throughout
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
    std::vector<int> polygonMaterials;   // 1 per polygon: a slot of the node's materials; empty: all in slot 0
    std::vector<double> vertexCreases;   // 1 per vertex, Softimage's 0 to 10; empty: none
    // Skinning: the positions are then those of the bound pose, and `bind` the mesh's world transform at that moment.
    std::vector<Bone> bones;
    Matrix bind;
    std::vector<Shape> shapes;
};

// What a material's picture files are used for.
enum Map { MapBaseColour, MapMetallic, MapRoughness, MapGlossiness, MapSpecular, MapNormal, MapBump, MapDisplacement,
           MapOpacity, MapEmission, MapOcclusion, MapTransmission,
           MapPacked,   // glTF's: occlusion in red, roughness in green, metallic in blue
           MapCount };
extern const char* const kMapNames[MapCount];

struct Material {
    std::wstring name;
    float colour[3] = {0.8f, 0.8f, 0.8f};
    float emission[3] = {0, 0, 0};       // colour times strength
    float metallic = 0.0f, roughness = 0.5f, specular = 0.5f, opacity = 1.0f, transmission = 0.0f, ior = 1.45f;
    // glTF's (used by the Vulkan PBR material)
    bool linear = false;                 // `colour` and `emission` are linear light, not screen colours
    int alphaMode = 0;                   // 0 opaque, 1 mask, 2 blend
    float alphaCutoff = 0.5f, normalScale = 1.0f, occlusionStrength = 1.0f;
    float specularFactor = 1.0f, specularColour[3] = {1, 1, 1};
    float coat = 0.0f, coatRoughness = 0.03f;                       // KHR_materials_clearcoat
    float sheen = 0.0f, sheenRoughness = 0.5f, sheenColour[3] = {1, 1, 1};   // KHR_materials_sheen (weight 1 when the file has it; linear colour)
    float anisotropy = 0.0f, anisotropyRotation = 0.0f;             // KHR_materials_anisotropy (the rotation in turns, as Cycles has it)
    std::wstring maps[MapCount];         // full paths; empty: none
    bool HasMaps() const { for (const std::wstring& m : maps) if (!m.empty()) return true; return false; }
};

enum class RotationOrder { XYZ, XZY, YXZ, YZX, ZXY, ZYX };   // as Softimage numbers them

// Cameras and lights look along their node's -Z, Y up, as in Softimage.
struct Camera {
    bool orthographic = false;
    double fieldOfView = 53.638;         // degrees, across the width
    double aspect = 4.0 / 3.0;
    double nearPlane = 0.1, farPlane = 32768.0;
    double orthoHeight = 10.0;
};

enum class LightType { Point, Directional, Spot, Area };
struct Light {
    LightType type = LightType::Point;
    float colour[3] = {1, 1, 1};
    double intensity = 1.0;
    double cone = 60.0;                  // degrees, a spot's whole angle
};

struct Node {
    std::wstring name;
    int parent = -1;                     // index into Scene::nodes; parents come before their children
    double translation[3] = {0, 0, 0};
    double rotation[3] = {0, 0, 0};      // degrees
    RotationOrder rotationOrder = RotationOrder::XYZ;
    double scale[3] = {1, 1, 1};
    bool softimageScaling = true;       // the parent's scale reaches this node without shearing it
    int mesh = -1;                       // index into Scene::meshes; -1: a plain node
    std::vector<int> materials;          // the mesh's material slots: indices into Scene::materials
    int camera = -1, light = -1;         // indices into Scene::cameras and Scene::lights
    bool joint = false;                  // part of a skeleton
    // Instances. Several nodes may name one mesh. Softimage instances whole models: such a node lists a copy of the
    // model's descendants as its own (marked `instanced`), for programs that know nothing of Softimage's kind.
    bool model = false;                  // a model that instances in this scene copy
    int instanceOf = -1;                 // the node of that model; -1: not an instance
    bool instanced = false;              // shown by an instance: a copy of one of its model's descendants
    // Animation, one entry per frame of the scene; empty: the value above holds throughout.
    std::vector<double> track;           // 9 per frame: translation, rotation, scale
    std::vector<double> fieldOfView;     // a camera's
    std::vector<double> intensity;       // a light's
    // Where Softimage puts the node (its global transform at the time of reading), in the scene's units. Softimage passes a parent's
    // scale on without shearing the child, which a product of the nodes' local transforms does not give; formats that multiply the
    // transforms (glTF) use this to tell where a node really stands.
    Matrix world;
    bool hasWorld = false;
};

struct Scene {
    double centimetresPerUnit = 10.0;    // Softimage's unit
    double frameRate = 30.0;
    int firstFrame = 1, lastFrame = 1;   // the sampled range, when something is animated
    std::vector<Camera> cameras;
    std::vector<Light> lights;
    int Frames() const { return lastFrame - firstFrame + 1; }
    bool Animated() const {
        for (const Node& n : nodes) if (!n.track.empty() || !n.fieldOfView.empty() || !n.intensity.empty()) return true;
        for (const Mesh& m : meshes) for (const Shape& s : m.shapes) if (!s.track.empty()) return true;
        return false;
    }
    std::vector<Node> nodes;
    std::vector<Mesh> meshes;
    std::vector<Material> materials;
};

Matrix operator*(const Matrix& a, const Matrix& b);
Matrix Inverse(const Matrix& m);   // of a transform (bottom row 0 0 0 1)
// Translation, rotation (degrees, in the given order) and scaling, applied scaling first.
Matrix Compose(const double translation[3], const double rotation[3], RotationOrder order, const double scale[3]);
// The same numbers back from a matrix; any shear is lost.
void Decompose(const Matrix& m, RotationOrder order, double translation[3], double rotation[3], double scale[3]);

// Brings each angle of a track within half a turn of the one before, so that curves do not jump by whole turns.
void Unroll(std::vector<double>& track);
// Whether a track holds more than one value per channel (`width` channels).
bool Varies(const std::vector<double>& track, int width, double tolerance = 1e-6);

// What differs between two scenes, one line each (at most `limit` lines); empty: they match within `tolerance`.
std::vector<std::wstring> Differences(const Scene& a, const Scene& b, double tolerance = 1e-4, size_t limit = 20);

}  // namespace xf
