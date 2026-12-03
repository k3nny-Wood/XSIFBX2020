#include "gltf_export.h"
#include "image_ops.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <unordered_map>

namespace xf {
namespace {

constexpr double kPi = 3.14159265358979323846;

// ---- text ----
std::string Utf8Of(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), &out[0], n, nullptr, nullptr);
    return out;
}

std::wstring Lower(std::wstring s) { for (wchar_t& c : s) c = wchar_t(towlower(c)); return s; }

std::string Number(double v) {
    if (!std::isfinite(v)) v = 0.0;
    char text[40];
    snprintf(text, sizeof text, "%.9g", v);
    return text;
}

// A small JSON writer: values go in order, keys come before their values.
struct Out {
    std::string s;
    std::vector<bool> empty;
    bool afterKey = false;
    void Prefix() {
        if (afterKey) { afterKey = false; return; }
        if (!empty.empty()) { if (!empty.back()) s += ','; empty.back() = false; }
    }
    static std::string Quote(const std::string& v) {
        std::string q = "\"";
        for (unsigned char c : v) {
            switch (c) {
                case '"': q += "\\\""; break; case '\\': q += "\\\\"; break; case '\n': q += "\\n"; break; case '\r': q += "\\r"; break; case '\t': q += "\\t"; break;
                default: if (c < 0x20) { char e[8]; snprintf(e, sizeof e, "\\u%04x", c); q += e; } else q += char(c);
            }
        }
        return q + "\"";
    }
    Out& Obj() { Prefix(); s += '{'; empty.push_back(true); return *this; }
    Out& Arr() { Prefix(); s += '['; empty.push_back(true); return *this; }
    Out& End(char c) { s += c; empty.pop_back(); return *this; }
    Out& EndObj() { return End('}'); }
    Out& EndArr() { return End(']'); }
    Out& Key(const char* k) { Prefix(); s += Quote(k); s += ':'; afterKey = true; return *this; }
    Out& Str(const std::string& v) { Prefix(); s += Quote(v); return *this; }
    Out& Num(double v) { Prefix(); s += Number(v); return *this; }
    Out& Int(long long v) { Prefix(); s += std::to_string(v); return *this; }
    Out& Bool(bool v) { Prefix(); s += v ? "true" : "false"; return *this; }
    Out& Raw(const std::string& v) { Prefix(); s += v; return *this; }
    Out& Nums(const double* v, int n) { Arr(); for (int i = 0; i < n; ++i) Num(v[i]); return EndArr(); }
};

// ---- maths ----
Matrix Identity() { return Matrix(); }

void Apply(const Matrix& m, const double p[3], double q[3]) {
    for (int r = 0; r < 3; ++r) q[r] = m.m[r][0] * p[0] + m.m[r][1] * p[1] + m.m[r][2] * p[2] + m.m[r][3];
}

void Turn(const Matrix& m, const double d[3], double q[3]) {
    for (int r = 0; r < 3; ++r) q[r] = m.m[r][0] * d[0] + m.m[r][1] * d[1] + m.m[r][2] * d[2];
}

void Normalise(double v[3]) {
    const double l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-12) for (int i = 0; i < 3; ++i) v[i] /= l;
}

// A rotation matrix (its upper 3 x 3) as a quaternion x, y, z, w.
void Quaternion(const Matrix& m, double q[4]) {
    const double t = m.m[0][0] + m.m[1][1] + m.m[2][2];
    if (t > 0) {
        const double s = std::sqrt(t + 1.0) * 2.0;
        q[3] = 0.25 * s; q[0] = (m.m[2][1] - m.m[1][2]) / s; q[1] = (m.m[0][2] - m.m[2][0]) / s; q[2] = (m.m[1][0] - m.m[0][1]) / s;
    } else if (m.m[0][0] > m.m[1][1] && m.m[0][0] > m.m[2][2]) {
        const double s = std::sqrt(1.0 + m.m[0][0] - m.m[1][1] - m.m[2][2]) * 2.0;
        q[3] = (m.m[2][1] - m.m[1][2]) / s; q[0] = 0.25 * s; q[1] = (m.m[0][1] + m.m[1][0]) / s; q[2] = (m.m[0][2] + m.m[2][0]) / s;
    } else if (m.m[1][1] > m.m[2][2]) {
        const double s = std::sqrt(1.0 + m.m[1][1] - m.m[0][0] - m.m[2][2]) * 2.0;
        q[3] = (m.m[0][2] - m.m[2][0]) / s; q[0] = (m.m[0][1] + m.m[1][0]) / s; q[1] = 0.25 * s; q[2] = (m.m[1][2] + m.m[2][1]) / s;
    } else {
        const double s = std::sqrt(1.0 + m.m[2][2] - m.m[0][0] - m.m[1][1]) * 2.0;
        q[3] = (m.m[1][0] - m.m[0][1]) / s; q[0] = (m.m[0][2] + m.m[2][0]) / s; q[1] = (m.m[1][2] + m.m[2][1]) / s; q[2] = 0.25 * s;
    }
    const double l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (l > 0) for (int i = 0; i < 4; ++i) q[i] /= l;
}

// The rotation of a node's Euler angles (degrees, in its order) as a quaternion.
void RotationOf(const double degrees[3], RotationOrder order, double q[4]) {
    const double zero[3] = {0, 0, 0}, one[3] = {1, 1, 1};
    Quaternion(Compose(zero, degrees, order, one), q);
}

double ToLinear(double c) { c = (std::min)((std::max)(c, 0.0), 1.0); return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }

bool ReadAll(const std::wstring& path, std::string& bytes) {
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f) return false;
    bytes.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return true;
}

bool WriteAll(const std::wstring& path, const std::string& bytes) {
    std::ofstream f(path.c_str(), std::ios::binary | std::ios::trunc);
    return f && f.write(bytes.data(), std::streamsize(bytes.size()));
}

std::wstring FolderOf(const std::wstring& path) {
    const size_t cut = path.find_last_of(L"\\/");
    return cut == std::wstring::npos ? std::wstring(L".") : path.substr(0, cut);
}

std::wstring StemOf(const std::wstring& path) {
    const size_t cut = path.find_last_of(L"\\/");
    std::wstring name = cut == std::wstring::npos ? path : path.substr(cut + 1);
    const size_t dot = name.find_last_of(L'.');
    return dot == std::wstring::npos ? name : name.substr(0, dot);
}

std::string UriOf(const std::wstring& relative) {   // a relative path as a URI
    std::string out;
    for (unsigned char c : Utf8Of(relative)) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '/') out += char(c);
        else if (c == '\\') out += '/';
        else { char e[8]; snprintf(e, sizeof e, "%%%02X", c); out += e; }
    }
    return out;
}

std::string SafeName(const std::wstring& name, const std::string& fallback) {
    std::string out;
    for (wchar_t c : name) out += (c < 128 && (isalnum(int(c)) || c == L'_' || c == L'-')) ? char(c) : '_';
    return out.empty() ? fallback : out;
}

struct Exporter {
    const Scene& in;
    const GltfExportOptions& options;
    std::vector<std::wstring>& notes;
    const double k;                      // metres per unit
    std::string bin;
    std::vector<std::string> views, accessors, meshes, materials, textures, nodes, cameras, lights, skins, animations;
    struct Image { std::string bytes, mime, name; };
    std::vector<Image> images;
    std::map<std::string, int> textureOf, imageOf;
    std::set<std::string> told, imageNames;
    bool usesLights = false, usesEmissiveStrength = false, usesIor = false, usesTransmission = false, usesSpecular = false, usesCoat = false, usesSheen = false, usesAnisotropy = false;

    Exporter(const Scene& s, const GltfExportOptions& o, std::vector<std::wstring>& n) : in(s), options(o), notes(n), k(s.centimetresPerUnit / 100.0) {}

    void Tell(const std::wstring& what) { if (told.insert(Utf8Of(what)).second) notes.push_back(L"glTF: " + what); }

    // ---- the buffer ----
    int AddView(const void* data, size_t length, int target) {
        while (bin.size() % 4) bin += '\0';
        const size_t offset = bin.size();
        bin.append(static_cast<const char*>(data), length);
        Out o;
        o.Obj().Key("buffer").Int(0).Key("byteOffset").Int(static_cast<long long>(offset)).Key("byteLength").Int(static_cast<long long>(length));
        if (target) o.Key("target").Int(target);
        o.EndObj();
        views.push_back(o.s);
        return int(views.size()) - 1;
    }

    int AddAccessor(int view, int component, size_t count, const char* type, const std::vector<double>* low = nullptr, const std::vector<double>* high = nullptr) {
        Out o;
        o.Obj().Key("bufferView").Int(view).Key("componentType").Int(component).Key("count").Int(static_cast<long long>(count)).Key("type").Str(type);
        if (low && high) {
            o.Key("min").Nums(low->data(), int(low->size()));
            o.Key("max").Nums(high->data(), int(high->size()));
        }
        o.EndObj();
        accessors.push_back(o.s);
        return int(accessors.size()) - 1;
    }

    int FloatAccessor(const std::vector<float>& v, int width, bool bounds, int target = 34962) {
        const char* type = width == 1 ? "SCALAR" : width == 2 ? "VEC2" : width == 3 ? "VEC3" : width == 4 ? "VEC4" : "MAT4";
        const size_t count = v.size() / size_t(width);
        std::vector<double> low, high;
        if (bounds && count) {
            low.assign(size_t(width), 1e300); high.assign(size_t(width), -1e300);
            for (size_t i = 0; i < count; ++i) for (int c = 0; c < width; ++c) { const double x = v[i * size_t(width) + size_t(c)]; low[size_t(c)] = (std::min)(low[size_t(c)], x); high[size_t(c)] = (std::max)(high[size_t(c)], x); }
        }
        return AddAccessor(AddView(v.data(), v.size() * 4, target), 5126, count, type, bounds && count ? &low : nullptr, bounds && count ? &high : nullptr);
    }

    // ---- pictures ----
    int AddImage(const std::string& key, const std::string& bytes, const std::string& mime, const std::string& nameHint) {
        const auto known = imageOf.find(key);
        if (known != imageOf.end()) return known->second;
        std::string name = nameHint;
        for (int n = 2; !imageNames.insert(name).second; ++n) name = nameHint + "_" + std::to_string(n);
        images.push_back({bytes, mime, name});
        return imageOf[key] = int(images.size()) - 1;
    }

    int TextureOfImage(int image) {
        const std::string key = "t" + std::to_string(image);
        const auto known = textureOf.find(key);
        if (known != textureOf.end()) return known->second;
        Out o;
        o.Obj().Key("source").Int(image).EndObj();
        textures.push_back(o.s);
        return textureOf[key] = int(textures.size()) - 1;
    }

    // A picture file as it is, or as a PNG when glTF cannot take its type.
    int FileTexture(const std::wstring& path, const std::string& nameHint, bool wantAlpha = false) {
        const std::string key = "f" + Utf8Of(path) + (wantAlpha ? "|a" : "");
        const auto known = imageOf.find(key);
        if (known != imageOf.end()) return TextureOfImage(known->second);
        const std::wstring ext = Lower(path.size() > 4 ? path.substr(path.find_last_of(L'.') == std::wstring::npos ? path.size() : path.find_last_of(L'.')) : std::wstring());
        std::string bytes, mime;
        if (ext == L".png" || ext == L".jpg" || ext == L".jpeg") {
            if (!ReadAll(path, bytes)) { Tell(L"the picture " + path + L" could not be read"); return -1; }
            mime = ext == L".png" ? "image/png" : "image/jpeg";
        } else {
            Bitmap b;
            if (!ReadBitmap(path, b) || !EncodePng(b, true, bytes)) { Tell(L"the picture " + path + L" could not be converted (its type is not readable)"); return -1; }
            mime = "image/png";
        }
        return TextureOfImage(AddImage(key, bytes, mime, SafeName(StemOf(path), nameHint)));
    }

    int BitmapTexture(const std::string& key, const Bitmap& bitmap, bool alpha, const std::string& nameHint) {
        const auto known = imageOf.find(key);
        if (known != imageOf.end()) return TextureOfImage(known->second);
        std::string bytes;
        if (!EncodePng(bitmap, alpha, bytes)) { Tell(L"a picture could not be encoded"); return -1; }
        return TextureOfImage(AddImage(key, bytes, "image/png", nameHint));
    }

    // ---- materials ----
    std::map<int, int> materialOut;
    std::map<std::string, int> materialByContent;   // materials alike but for their names are written once
    int merged = 0;

    static bool Bright(const float c[3]) { return c[0] + c[1] + c[2] > 0.0f; }

    int MaterialOf(int index) {
        if (index < 0 || size_t(index) >= in.materials.size()) return -1;
        const auto known = materialOut.find(index);
        if (known != materialOut.end()) return known->second;
        const Material& m = in.materials[size_t(index)];
        const std::string name = Utf8Of(m.name), hint = SafeName(m.name, "material");
        auto colour = [&](float c) { return m.linear ? double(c) : ToLinear(c); };
        auto has = [&](int map) { return !m.maps[map].empty(); };
        Out o;
        o.Obj().Key("name").Str(name);
        o.Key("pbrMetallicRoughness").Obj();

        // base colour, with the opacity picture as its alpha
        double base[4] = {colour(m.colour[0]), colour(m.colour[1]), colour(m.colour[2]), m.opacity};
        int alphaMode = m.alphaMode;
        int baseTexture = -1;
        if (has(MapOpacity)) {
            Bitmap colourPicture, opacity, packed;
            const bool haveOpacity = ReadBitmap(m.maps[MapOpacity], opacity);
            const bool haveColour = has(MapBaseColour) && ReadBitmap(m.maps[MapBaseColour], colourPicture);
            if (haveOpacity) {
                Source s[4];
                const Bitmap white = [&] { Bitmap w; w.width = 1; w.height = 1; w.rgba = {255, 255, 255, 255}; return w; }();
                s[0].image = s[1].image = s[2].image = haveColour ? &colourPicture : &white;
                s[0].channel = Channel::Red; s[1].channel = Channel::Green; s[2].channel = Channel::Blue;
                s[3].image = &opacity; s[3].channel = Channel::Grey;
                if (Pack(s, packed)) baseTexture = BitmapTexture("rgba" + Utf8Of(m.maps[MapBaseColour]) + "|" + Utf8Of(m.maps[MapOpacity]), packed, true, hint + "_baseColor");
                base[3] = 1.0;
                if (alphaMode == 0) alphaMode = 2;
            }
        } else if (has(MapBaseColour)) {
            baseTexture = FileTexture(m.maps[MapBaseColour], hint + "_baseColor", alphaMode != 0);
        }
        if (baseTexture < 0 && has(MapBaseColour) && !has(MapOpacity)) Tell(m.name + L": its colour picture could not be used");
        if (alphaMode == 0 && base[3] < 0.999) alphaMode = 2;
        o.Key("baseColorFactor").Nums(base, 4);
        if (baseTexture >= 0) o.Key("baseColorTexture").Obj().Key("index").Int(baseTexture).EndObj();

        // metallic and roughness: one picture, occlusion in red, roughness in green, metallic in blue
        double metallic = m.metallic, roughness = m.roughness;
        int occlusionTexture = -1, mrTexture = -1;
        const bool rough = has(MapRoughness) || has(MapGlossiness), metal = has(MapMetallic);
        if (has(MapPacked)) {
            mrTexture = FileTexture(m.maps[MapPacked], hint + "_orm");
            if (mrTexture >= 0) { metallic = 1.0; roughness = 1.0; if (!has(MapOcclusion)) occlusionTexture = mrTexture; }
        } else if (rough || metal) {
            Bitmap occ, ro, me, packed;
            const bool hasOcc = has(MapOcclusion) && ReadBitmap(m.maps[MapOcclusion], occ);
            const std::wstring& roughFile = has(MapRoughness) ? m.maps[MapRoughness] : m.maps[MapGlossiness];
            const bool hasRough = rough && ReadBitmap(roughFile, ro), hasMetal = metal && ReadBitmap(m.maps[MapMetallic], me);
            Source s[4];
            s[0].image = hasOcc ? &occ : nullptr; s[0].channel = hasOcc ? Channel::Red : Channel::Constant; s[0].constant = 255;
            s[1].image = hasRough ? &ro : nullptr; s[1].channel = hasRough ? (has(MapRoughness) ? Channel::Grey : Channel::InvertedGrey) : Channel::Constant; s[1].constant = uint8_t(std::lround((std::min)((std::max)(roughness, 0.0), 1.0) * 255.0));
            s[2].image = hasMetal ? &me : nullptr; s[2].channel = hasMetal ? Channel::Grey : Channel::Constant; s[2].constant = uint8_t(std::lround((std::min)((std::max)(metallic, 0.0), 1.0) * 255.0));
            s[3].channel = Channel::Constant; s[3].constant = 255;
            if ((hasRough || hasMetal) && Pack(s, packed)) {
                const std::string key = "orm" + Utf8Of(m.maps[MapOcclusion]) + "|" + Utf8Of(roughFile) + (has(MapGlossiness) && !has(MapRoughness) ? "!" : "") + "|" + Utf8Of(m.maps[MapMetallic]) +
                                        "|" + std::to_string(s[1].constant) + "," + std::to_string(s[2].constant);
                mrTexture = BitmapTexture(key, packed, false, hint + "_orm");
                if (mrTexture >= 0) { metallic = 1.0; roughness = 1.0; if (hasOcc) occlusionTexture = mrTexture; }
            } else Tell(m.name + L": its roughness or metallic picture could not be read");
        }
        if (occlusionTexture < 0 && has(MapOcclusion)) occlusionTexture = FileTexture(m.maps[MapOcclusion], hint + "_occlusion");
        o.Key("metallicFactor").Num(metallic).Key("roughnessFactor").Num(roughness);
        if (mrTexture >= 0) o.Key("metallicRoughnessTexture").Obj().Key("index").Int(mrTexture).EndObj();
        o.EndObj();   // pbrMetallicRoughness

        if (has(MapNormal)) {
            const int t = FileTexture(m.maps[MapNormal], hint + "_normal");
            if (t >= 0) { o.Key("normalTexture").Obj().Key("index").Int(t); if (std::fabs(m.normalScale - 1.0f) > 1e-6) o.Key("scale").Num(m.normalScale); o.EndObj(); }
        }
        if (occlusionTexture >= 0) { o.Key("occlusionTexture").Obj().Key("index").Int(occlusionTexture); if (m.occlusionStrength < 0.999f) o.Key("strength").Num(m.occlusionStrength); o.EndObj(); }

        // emission: a colour at most 1 and a strength
        const double glow[3] = {m.emission[0], m.emission[1], m.emission[2]};   // colour times strength: a light level, kept as it is
        const double peak = (std::max)((std::max)(glow[0], glow[1]), glow[2]);
        const bool emits = peak > 0.0;
        if (emits) {
            double factor[3] = {glow[0], glow[1], glow[2]};
            if (peak > 1.0) { for (double& f : factor) f /= peak; usesEmissiveStrength = true; }
            o.Key("emissiveFactor").Nums(factor, 3);
            if (has(MapEmission)) { const int t = FileTexture(m.maps[MapEmission], hint + "_emissive"); if (t >= 0) o.Key("emissiveTexture").Obj().Key("index").Int(t).EndObj(); }
        } else if (has(MapEmission)) Tell(m.name + L": its emission picture is not written (its strength is 0)");
        if (alphaMode == 1) o.Key("alphaMode").Str("MASK").Key("alphaCutoff").Num(m.alphaCutoff);
        else if (alphaMode == 2) o.Key("alphaMode").Str("BLEND");
        o.Key("doubleSided").Bool(true);

        // extensions
        std::string extension;
        Out e;
        e.Obj();
        bool any = false;
        if (emits && peak > 1.0) { e.Key("KHR_materials_emissive_strength").Obj().Key("emissiveStrength").Num(peak).EndObj(); any = true; }
        if (std::fabs(m.ior - 1.5f) > 1e-3f && m.ior >= 1.0f) { e.Key("KHR_materials_ior").Obj().Key("ior").Num(m.ior).EndObj(); usesIor = true; any = true; }
        if (m.transmission > 0.001f) { e.Key("KHR_materials_transmission").Obj().Key("transmissionFactor").Num(m.transmission).EndObj(); usesTransmission = true; any = true; }
        {
            const double factor = std::fabs(m.specularFactor - 1.0f) > 1e-3f ? m.specularFactor : std::fabs(m.specular - 0.5f) > 1e-3f ? (std::min)(m.specular * 2.0f, 1.0f) : 1.0f;
            const bool tinted = std::fabs(m.specularColour[0] - 1.0f) > 1e-3f || std::fabs(m.specularColour[1] - 1.0f) > 1e-3f || std::fabs(m.specularColour[2] - 1.0f) > 1e-3f;
            if (std::fabs(factor - 1.0) > 1e-3 || tinted) {
                e.Key("KHR_materials_specular").Obj().Key("specularFactor").Num(factor);
                if (tinted) { const double c[3] = {m.specularColour[0], m.specularColour[1], m.specularColour[2]}; e.Key("specularColorFactor").Nums(c, 3); }
                e.EndObj();
                usesSpecular = true; any = true;
            }
        }
        if (m.coat > 0.001f) {
            e.Key("KHR_materials_clearcoat").Obj().Key("clearcoatFactor").Num(m.coat).Key("clearcoatRoughnessFactor").Num(m.coatRoughness).EndObj();
            usesCoat = true; any = true;
        }
        if (m.sheen > 0.001f) {   // the weight is folded into the colour
            const double c[3] = {m.sheenColour[0] * m.sheen, m.sheenColour[1] * m.sheen, m.sheenColour[2] * m.sheen};
            if (c[0] + c[1] + c[2] > 0.0) {
                e.Key("KHR_materials_sheen").Obj().Key("sheenColorFactor").Nums(c, 3).Key("sheenRoughnessFactor").Num(m.sheenRoughness).EndObj();
                usesSheen = true; any = true;
            }
        }
        if (m.anisotropy > 0.001f) {
            e.Key("KHR_materials_anisotropy").Obj().Key("anisotropyStrength").Num(m.anisotropy).Key("anisotropyRotation").Num(m.anisotropyRotation * 6.283185307179586).EndObj();
            usesAnisotropy = true; any = true;
        }
        e.EndObj();
        if (any) o.Key("extensions").Raw(e.s);
        if (has(MapBump) || has(MapDisplacement)) Tell(m.name + L": bump and displacement pictures are not written");
        if (has(MapSpecular) || has(MapTransmission)) Tell(m.name + L": specular and transmission pictures are not written");
        o.EndObj();
        const std::string head = "{\"name\":" + Out::Quote(name);
        const std::string content = o.s.compare(0, head.size(), head) == 0 ? o.s.substr(head.size()) : o.s;
        const auto same = materialByContent.find(content);
        if (same != materialByContent.end()) {
            if (++merged == 1) Tell(L"materials that are alike apart from their names are written once");
            return materialOut[index] = same->second;
        }
        materials.push_back(o.s);
        return materialOut[index] = materialByContent[content] = int(materials.size()) - 1;
    }

    // ---- meshes ----
    // Normals per corner: the mesh's own, else smooth ones that stop at hard edges.
    static void CornerNormals(const Mesh& mesh, std::vector<float>& out) {
        const size_t corners = mesh.cornerVertices.size();
        if (mesh.normals.size() == corners * 3) { out = mesh.normals; return; }
        std::vector<size_t> start(mesh.polygonSizes.size() + 1, 0);
        for (size_t p = 0; p < mesh.polygonSizes.size(); ++p) start[p + 1] = start[p] + size_t(mesh.polygonSizes[p]);
        std::vector<std::array<double, 3>> face(mesh.polygonSizes.size());
        std::vector<int> polygonOf(corners, 0);
        for (size_t p = 0; p < mesh.polygonSizes.size(); ++p) {
            double n[3] = {0, 0, 0};
            const size_t a = start[p], s = size_t(mesh.polygonSizes[p]);
            for (size_t i = 0; i < s; ++i) {   // Newell's method
                const double* v0 = &mesh.positions[size_t(mesh.cornerVertices[a + i]) * 3];
                const double* v1 = &mesh.positions[size_t(mesh.cornerVertices[a + (i + 1) % s]) * 3];
                n[0] += (v0[1] - v1[1]) * (v0[2] + v1[2]); n[1] += (v0[2] - v1[2]) * (v0[0] + v1[0]); n[2] += (v0[0] - v1[0]) * (v0[1] + v1[1]);
                polygonOf[a + i] = int(p);
            }
            Normalise(n);
            face[p] = {n[0], n[1], n[2]};
        }
        // which polygons share an edge: the edge of a corner runs to the next corner of its polygon
        std::map<std::pair<int, int>, std::vector<size_t>> edges;
        const bool hasHard = mesh.hard.size() == corners;
        for (size_t p = 0; p < mesh.polygonSizes.size(); ++p) {
            const size_t a = start[p], s = size_t(mesh.polygonSizes[p]);
            for (size_t i = 0; i < s; ++i) {
                const int v0 = mesh.cornerVertices[a + i], v1 = mesh.cornerVertices[a + (i + 1) % s];
                edges[{(std::min)(v0, v1), (std::max)(v0, v1)}].push_back(a + i);
            }
        }
        std::vector<std::vector<size_t>> around(mesh.positions.size() / 3);
        for (size_t c = 0; c < corners; ++c) around[size_t(mesh.cornerVertices[c])].push_back(c);
        out.assign(corners * 3, 0.0f);
        for (size_t v = 0; v < around.size(); ++v) {
            const std::vector<size_t>& list = around[v];
            // groups of corners joined across edges that are not hard
            std::vector<int> group(list.size());
            for (size_t i = 0; i < list.size(); ++i) group[i] = int(i);
            auto find = [&](int x) { while (group[size_t(x)] != x) x = group[size_t(x)]; return x; };
            auto cornerOfPolygonAt = [&](int polygon) -> int {
                for (size_t i = 0; i < list.size(); ++i) if (polygonOf[list[i]] == polygon) return int(i);
                return -1;
            };
            for (size_t i = 0; i < list.size(); ++i) {
                const size_t c = list[i];
                const size_t p = size_t(polygonOf[c]), a = start[p], s = size_t(mesh.polygonSizes[p]), at = c - a;
                // the two edges meeting at this corner: the one it starts and the one that ends here
                const size_t own[2] = {c, a + (at + s - 1) % s};
                for (size_t edgeCorner : own) {
                    const int v0 = mesh.cornerVertices[edgeCorner];
                    const size_t pp = size_t(polygonOf[edgeCorner]), aa = start[pp], ss = size_t(mesh.polygonSizes[pp]);
                    const int v1 = mesh.cornerVertices[aa + (edgeCorner - aa + 1) % ss];
                    if (hasHard && mesh.hard[edgeCorner]) continue;
                    for (size_t other : edges[{(std::min)(v0, v1), (std::max)(v0, v1)}]) {
                        if (other == edgeCorner || (hasHard && mesh.hard[other])) continue;
                        const int j = cornerOfPolygonAt(polygonOf[other]);
                        if (j >= 0) group[size_t(find(int(i)))] = find(j);
                    }
                }
            }
            std::map<int, std::array<double, 3>> sums;
            for (size_t i = 0; i < list.size(); ++i) {
                auto& sum = sums[find(int(i))];
                const std::array<double, 3>& f = face[size_t(polygonOf[list[i]])];
                for (int c = 0; c < 3; ++c) sum[size_t(c)] += f[size_t(c)];
            }
            for (size_t i = 0; i < list.size(); ++i) {
                double n[3] = {sums[find(int(i))][0], sums[find(int(i))][1], sums[find(int(i))][2]};
                Normalise(n);
                for (int c = 0; c < 3; ++c) out[list[i] * 3 + size_t(c)] = float(n[c]);
            }
        }
    }

    std::map<std::string, int> meshOut;

    int MeshOf(int nodeIndex) {
        const Node& node = in.nodes[size_t(nodeIndex)];
        const Mesh& mesh = in.meshes[size_t(node.mesh)];
        const bool skinned = !mesh.bones.empty();
        std::string key = skinned ? "n" + std::to_string(nodeIndex) : "m" + std::to_string(node.mesh);
        for (int m : node.materials) key += "," + std::to_string(m);
        const auto known = meshOut.find(key);
        if (known != meshOut.end()) return known->second;

        std::vector<float> normals;
        CornerNormals(mesh, normals);
        const size_t vertexCount = mesh.positions.size() / 3;
        // skinning: each vertex's strongest four joints
        struct Influence { int joint; float weight; };
        std::vector<std::vector<Influence>> influences(skinned ? vertexCount : 0);
        if (skinned) {
            for (size_t b = 0; b < mesh.bones.size(); ++b)
                for (size_t i = 0; i < mesh.bones[b].vertices.size(); ++i) {
                    const int v = mesh.bones[b].vertices[i];
                    if (v >= 0 && size_t(v) < vertexCount) influences[size_t(v)].push_back({int(b), mesh.bones[b].weights[i]});
                }
            for (auto& list : influences) {
                std::sort(list.begin(), list.end(), [](const Influence& a, const Influence& b) { return a.weight > b.weight; });
                if (list.size() > 4) list.resize(4);
                float sum = 0;
                for (const Influence& i : list) sum += i.weight;
                if (sum > 0) for (Influence& i : list) i.weight /= sum;
            }
        }
        // shape keys as dense offsets
        std::vector<std::vector<float>> dense(mesh.shapes.size());
        for (size_t s = 0; s < mesh.shapes.size(); ++s) {
            dense[s].assign(vertexCount * 3, 0.0f);
            const Shape& shape = mesh.shapes[s];
            for (size_t i = 0; i < shape.vertices.size(); ++i)
                if (shape.vertices[i] >= 0 && size_t(shape.vertices[i]) < vertexCount) for (int c = 0; c < 3; ++c) dense[s][size_t(shape.vertices[i]) * 3 + size_t(c)] = shape.offsets[i * 3 + size_t(c)];
        }

        struct Primitive {
            std::vector<float> position, normal, uv0, uv1, colour, weight;
            std::vector<uint16_t> joint;
            std::vector<int> origin;
            std::vector<uint32_t> index;
            std::unordered_map<std::string, uint32_t> seen;
        };
        std::map<int, Primitive> primitives;
        const bool hasUv0 = !mesh.uvs.empty(), hasUv1 = mesh.uvs.size() > 1, hasColour = !mesh.colours.empty();
        size_t corner = 0;
        for (size_t p = 0; p < mesh.polygonSizes.size(); ++p) {
            const size_t size = size_t(mesh.polygonSizes[p]);
            const int slot = p < mesh.polygonMaterials.size() ? mesh.polygonMaterials[p] : 0;
            Primitive& prim = primitives[slot];
            auto vertex = [&](size_t c) -> uint32_t {
                float key[12];
                const int v = mesh.cornerVertices[c];
                key[0] = float(v); std::memcpy(&key[1], &normals[c * 3], 12);
                key[4] = hasUv0 ? mesh.uvs[0].values[c * 3] : 0.0f; key[5] = hasUv0 ? mesh.uvs[0].values[c * 3 + 1] : 0.0f;
                key[6] = hasUv1 ? mesh.uvs[1].values[c * 3] : 0.0f; key[7] = hasUv1 ? mesh.uvs[1].values[c * 3 + 1] : 0.0f;
                for (int i = 0; i < 4; ++i) key[8 + i] = hasColour ? mesh.colours[0].values[c * 4 + size_t(i)] : 1.0f;
                const std::string id(reinterpret_cast<const char*>(key), sizeof key);
                const auto found = prim.seen.find(id);
                if (found != prim.seen.end()) return found->second;
                const uint32_t at = uint32_t(prim.origin.size());
                prim.seen[id] = at;
                prim.origin.push_back(v);
                double position[3] = {mesh.positions[size_t(v) * 3], mesh.positions[size_t(v) * 3 + 1], mesh.positions[size_t(v) * 3 + 2]}, q[3];
                if (skinned) { Apply(mesh.bind, position, q); } else { q[0] = position[0]; q[1] = position[1]; q[2] = position[2]; }
                for (int i = 0; i < 3; ++i) prim.position.push_back(float(q[i] * k));
                double n[3] = {normals[c * 3], normals[c * 3 + 1], normals[c * 3 + 2]}, nq[3];
                if (skinned) { Turn(mesh.bind, n, nq); Normalise(nq); } else { nq[0] = n[0]; nq[1] = n[1]; nq[2] = n[2]; }
                for (int i = 0; i < 3; ++i) prim.normal.push_back(float(nq[i]));
                if (hasUv0) { prim.uv0.push_back(key[4]); prim.uv0.push_back(1.0f - key[5]); }
                if (hasUv1) { prim.uv1.push_back(key[6]); prim.uv1.push_back(1.0f - key[7]); }
                if (hasColour) for (int i = 0; i < 4; ++i) prim.colour.push_back(key[8 + i]);
                if (skinned) {
                    const std::vector<Influence>& list = influences[size_t(v)];
                    for (int i = 0; i < 4; ++i) { prim.joint.push_back(i < int(list.size()) ? uint16_t(list[size_t(i)].joint) : uint16_t(0)); prim.weight.push_back(i < int(list.size()) ? list[size_t(i)].weight : 0.0f); }
                }
                return at;
            };
            for (size_t i = 1; i + 1 < size; ++i) {
                const uint32_t a = vertex(corner), b = vertex(corner + i), c = vertex(corner + i + 1);
                if (a == b || b == c || a == c) continue;
                prim.index.push_back(a); prim.index.push_back(b); prim.index.push_back(c);
            }
            corner += size;
        }

        Out o;
        o.Obj().Key("name").Str(Utf8Of(node.name));
        o.Key("primitives").Arr();
        int written = 0;
        for (auto& entry : primitives) {
            Primitive& prim = entry.second;
            if (prim.index.empty()) continue;
            ++written;
            o.Obj().Key("attributes").Obj();
            o.Key("POSITION").Int(FloatAccessor(prim.position, 3, true));
            o.Key("NORMAL").Int(FloatAccessor(prim.normal, 3, false));
            if (hasUv0) o.Key("TEXCOORD_0").Int(FloatAccessor(prim.uv0, 2, false));
            if (hasUv1) o.Key("TEXCOORD_1").Int(FloatAccessor(prim.uv1, 2, false));
            if (hasColour) o.Key("COLOR_0").Int(FloatAccessor(prim.colour, 4, false));
            if (skinned) {
                o.Key("JOINTS_0").Int(AddAccessor(AddView(prim.joint.data(), prim.joint.size() * 2, 34962), 5123, prim.joint.size() / 4, "VEC4"));
                o.Key("WEIGHTS_0").Int(FloatAccessor(prim.weight, 4, false));
            }
            o.EndObj();
            if (prim.origin.size() < 65535) {
                std::vector<uint16_t> narrow(prim.index.begin(), prim.index.end());
                o.Key("indices").Int(AddAccessor(AddView(narrow.data(), narrow.size() * 2, 34963), 5123, narrow.size(), "SCALAR"));
            } else o.Key("indices").Int(AddAccessor(AddView(prim.index.data(), prim.index.size() * 4, 34963), 5125, prim.index.size(), "SCALAR"));
            const size_t slot = size_t(entry.first);
            if (slot < node.materials.size()) { const int m = MaterialOf(node.materials[slot]); if (m >= 0) o.Key("material").Int(m); }
            if (!mesh.shapes.empty()) {
                o.Key("targets").Arr();
                for (size_t s = 0; s < mesh.shapes.size(); ++s) {
                    std::vector<float> delta;
                    for (int v : prim.origin) {
                        double d[3] = {dense[s][size_t(v) * 3], dense[s][size_t(v) * 3 + 1], dense[s][size_t(v) * 3 + 2]}, q[3];
                        if (skinned) Turn(mesh.bind, d, q); else { q[0] = d[0]; q[1] = d[1]; q[2] = d[2]; }
                        for (int c = 0; c < 3; ++c) delta.push_back(float(q[c] * k));
                    }
                    o.Obj().Key("POSITION").Int(FloatAccessor(delta, 3, true)).EndObj();
                }
                o.EndArr();
            }
            o.EndObj();
        }
        o.EndArr();
        if (!mesh.shapes.empty()) {
            o.Key("weights").Arr();
            for (const Shape& s : mesh.shapes) o.Num(s.weight);
            o.EndArr();
            o.Key("extras").Obj().Key("targetNames").Arr();
            for (const Shape& s : mesh.shapes) o.Str(Utf8Of(s.name));
            o.EndArr().EndObj();
        }
        o.EndObj();
        if (!written) return meshOut[key] = -1;   // nothing to draw: a glTF mesh needs a primitive
        meshes.push_back(o.s);
        return meshOut[key] = int(meshes.size()) - 1;
    }

    // ---- the scene ----
    bool Run(const std::wstring& path, std::wstring& error) {
        const size_t count = in.nodes.size();
        std::vector<int> skinOf(count, -1), meshIndex(count, -1);
        std::vector<char> pulledOut(count, 0);   // skinned meshes: glTF ignores their node's transform, so they stand at the root
        // meshes first: a skin needs the joints' node numbers, which are the scene's own
        for (size_t i = 0; i < count; ++i) {
            const Node& n = in.nodes[i];
            if (n.mesh < 0 || size_t(n.mesh) >= in.meshes.size()) continue;
            meshIndex[i] = MeshOf(int(i));
            const Mesh& mesh = in.meshes[size_t(n.mesh)];
            if (meshIndex[i] >= 0 && !mesh.bones.empty()) {
                pulledOut[i] = 1;
                std::vector<float> matrices;
                Out s;
                s.Obj().Key("joints").Arr();
                for (const Bone& b : mesh.bones) {
                    s.Int(b.node);
                    const Matrix inverse = Inverse(b.bind);
                    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) matrices.push_back(float(inverse.m[r][c] * (r < 3 && c == 3 ? k : 1.0)));
                }
                s.EndArr();
                s.Key("inverseBindMatrices").Int(AddAccessor(AddView(matrices.data(), matrices.size() * 4, 0), 5126, mesh.bones.size(), "MAT4"));
                s.EndObj();
                skins.push_back(s.s);
                skinOf[i] = int(skins.size()) - 1;
            }
        }
        // cameras and lights
        std::vector<int> cameraIndex(in.cameras.size(), -1), lightIndex(in.lights.size(), -1);
        auto cameraOf = [&](int c) {
            if (c < 0 || size_t(c) >= in.cameras.size()) return -1;
            if (cameraIndex[size_t(c)] >= 0) return cameraIndex[size_t(c)];
            const Camera& cam = in.cameras[size_t(c)];
            Out o;
            o.Obj();
            if (cam.orthographic) {
                const double ymag = cam.orthoHeight * k / 2.0;
                o.Key("type").Str("orthographic").Key("orthographic").Obj().Key("xmag").Num(ymag * cam.aspect).Key("ymag").Num(ymag).Key("zfar").Num(cam.farPlane * k).Key("znear").Num(cam.nearPlane * k).EndObj();
            } else {
                const double yfov = 2.0 * std::atan(std::tan(cam.fieldOfView * kPi / 360.0) / (std::max)(cam.aspect, 1e-3));
                o.Key("type").Str("perspective").Key("perspective").Obj().Key("yfov").Num(yfov).Key("aspectRatio").Num(cam.aspect).Key("znear").Num((std::max)(cam.nearPlane * k, 1e-4));
                if (cam.farPlane * k < 1e5) o.Key("zfar").Num(cam.farPlane * k);
                o.EndObj();
            }
            o.EndObj();
            cameras.push_back(o.s);
            return cameraIndex[size_t(c)] = int(cameras.size()) - 1;
        };
        auto lightOf = [&](int l) {
            if (l < 0 || size_t(l) >= in.lights.size()) return -1;
            if (lightIndex[size_t(l)] >= 0) return lightIndex[size_t(l)];
            const Light& light = in.lights[size_t(l)];
            Out o;
            const char* type = light.type == LightType::Directional ? "directional" : light.type == LightType::Spot ? "spot" : "point";
            // Softimage's intensity to candela and lux, the reverse of the import (250 watts a unit, 683 lumens a watt)
            const double value = light.type == LightType::Directional ? light.intensity * 683.0 : light.intensity * 250.0 * 683.0 / (4.0 * kPi);
            const double colour[3] = {light.colour[0], light.colour[1], light.colour[2]};
            o.Obj().Key("type").Str(type).Key("color").Nums(colour, 3).Key("intensity").Num(value);
            if (light.type == LightType::Spot) o.Key("spot").Obj().Key("innerConeAngle").Num(0.0).Key("outerConeAngle").Num((std::min)(light.cone * kPi / 360.0, kPi / 2.0)).EndObj();
            if (light.type == LightType::Area) Tell(L"an area light is written as a point light");
            o.EndObj();
            lights.push_back(o.s);
            usesLights = true;
            return lightIndex[size_t(l)] = int(lights.size()) - 1;
        };
        // nodes: where each stands, so that glTF's product of transforms puts it where Softimage has it
        struct Place { int parent; double t[3], q[4], s[3]; };
        std::vector<Place> place(count);
        std::vector<Matrix> exact(count);   // the world transform the file gives each node (metres)
        int moved = 0, unsolved = 0;
        auto metres = [&](Matrix m) { for (int r = 0; r < 3; ++r) m.m[r][3] *= k; return m; };
        // a matrix as translation, rotation and scale if it is nothing else (no shear); otherwise false
        auto solve = [&](const Matrix& m, Place& p) {
            double rot[3];
            Decompose(m, RotationOrder::XYZ, p.t, rot, p.s);
            const double one[3] = {1, 1, 1};
            (void)one;
            const Matrix back = Compose(p.t, rot, RotationOrder::XYZ, p.s);
            double worst = 0.0, size = 1.0;
            for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) { worst = (std::max)(worst, std::fabs(back.m[r][c] - m.m[r][c])); size = (std::max)(size, std::fabs(m.m[r][c])); }
            if (worst > 1e-5 * size) return false;
            RotationOf(rot, RotationOrder::XYZ, p.q);
            return true;
        };
        auto close = [&](const Matrix& a, const Matrix& b) {
            double worst = 0.0, size = 1.0;
            for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) { worst = (std::max)(worst, std::fabs(a.m[r][c] - b.m[r][c])); size = (std::max)(size, std::fabs(b.m[r][c])); }
            return worst < 1e-5 * size;
        };
        for (size_t i = 0; i < count; ++i) {
            const Node& n = in.nodes[i];
            Place& p = place[i];
            p.parent = n.parent >= 0 && !pulledOut[i] && size_t(n.parent) < count ? n.parent : -1;
            for (int c = 0; c < 3; ++c) { p.t[c] = n.translation[c] * k; p.s[c] = n.scale[c]; }
            RotationOf(n.rotation, n.rotationOrder, p.q);
            const double zero[3] = {0, 0, 0};
            const double translation[3] = {p.t[0], p.t[1], p.t[2]};
            const Matrix standard = (p.parent >= 0 ? exact[size_t(p.parent)] : Identity()) * Compose(translation, n.rotation, n.rotationOrder, n.scale);
            (void)zero;
            exact[i] = standard;
            if (pulledOut[i] || !n.hasWorld) continue;
            const Matrix truth = metres(n.world);
            if (close(standard, truth)) continue;
            if (!n.track.empty()) continue;   // an animated node keeps its own curves (it moves, so where it stood when read tells nothing)
            Place tried = p;
            // under the same parent, if the difference is nothing but a different local transform
            if (p.parent >= 0 && solve(Inverse(exact[size_t(p.parent)]) * truth, tried)) { p = tried; exact[i] = truth; ++moved; continue; }
            // else at the root, where its world transform is its own
            tried.parent = -1;
            if (solve(truth, tried)) { p = tried; exact[i] = truth; ++moved; continue; }
            ++unsolved;
        }
        if (moved) Tell(std::to_wstring(moved) + L" object(s) were moved out of parents that scale them differently in Softimage (it passes a parent's scale on without shearing the child, which glTF cannot)");
        if (unsolved) Tell(std::to_wstring(unsolved) + L" object(s) do not stand where Softimage has them (animated or sheared)");
        std::vector<std::vector<int>> children(count);
        std::vector<int> roots;
        for (size_t i = 0; i < count; ++i) {
            if (place[i].parent >= 0) children[size_t(place[i].parent)].push_back(int(i));
            else roots.push_back(int(i));
        }
        for (size_t i = 0; i < count; ++i) {
            const Node& n = in.nodes[i];
            Out o;
            o.Obj().Key("name").Str(Utf8Of(n.name));
            if (!children[i].empty()) { o.Key("children").Arr(); for (int c : children[i]) o.Int(c); o.EndArr(); }
            if (!pulledOut[i]) {
                const Place& p = place[i];
                if (std::fabs(p.t[0]) + std::fabs(p.t[1]) + std::fabs(p.t[2]) > 1e-12) o.Key("translation").Nums(p.t, 3);
                if (std::fabs(p.q[0]) + std::fabs(p.q[1]) + std::fabs(p.q[2]) > 1e-12) o.Key("rotation").Nums(p.q, 4);
                if (std::fabs(p.s[0] - 1) + std::fabs(p.s[1] - 1) + std::fabs(p.s[2] - 1) > 1e-9) o.Key("scale").Nums(p.s, 3);
            }
            if (meshIndex[i] >= 0) o.Key("mesh").Int(meshIndex[i]);
            if (skinOf[i] >= 0) o.Key("skin").Int(skinOf[i]);
            const int cam = cameraOf(n.camera);
            if (cam >= 0) o.Key("camera").Int(cam);
            const int light = lightOf(n.light);
            if (light >= 0) o.Key("extensions").Obj().Key("KHR_lights_punctual").Obj().Key("light").Int(light).EndObj().EndObj();
            o.EndObj();
            nodes.push_back(o.s);
        }
        if (options.animation && in.Animated()) WriteAnimation(pulledOut);

        // pictures: inside the file, or beside it
        const bool binary = options.binary;
        std::vector<std::string> imageJson;
        const std::wstring folder = FolderOf(path), stem = StemOf(path), pictureFolder = stem + L"_textures";
        for (const Image& image : images) {
            Out o;
            o.Obj();
            if (binary) o.Key("bufferView").Int(AddView(image.bytes.data(), image.bytes.size(), 0)).Key("mimeType").Str(image.mime);
            else {
                CreateDirectoryW((folder + L"\\" + pictureFolder).c_str(), nullptr);
                const std::wstring file = pictureFolder + L"\\" + std::wstring(image.name.begin(), image.name.end()) + (image.mime == "image/png" ? L".png" : L".jpg");
                if (!WriteAll(folder + L"\\" + file, image.bytes)) { error = L"a picture could not be written to " + folder + L"\\" + file; return false; }
                o.Key("uri").Str(UriOf(file));
            }
            o.Key("name").Str(image.name).EndObj();
            imageJson.push_back(o.s);
        }

        Out j;
        j.Obj();
        j.Key("asset").Obj().Key("version").Str("2.0").Key("generator").Str("XsiFbx (Softimage)").EndObj();
        std::vector<std::string> used;
        if (usesLights) used.push_back("KHR_lights_punctual");
        if (usesEmissiveStrength) used.push_back("KHR_materials_emissive_strength");
        if (usesIor) used.push_back("KHR_materials_ior");
        if (usesTransmission) used.push_back("KHR_materials_transmission");
        if (usesSpecular) used.push_back("KHR_materials_specular");
        if (usesCoat) used.push_back("KHR_materials_clearcoat");
        if (usesSheen) used.push_back("KHR_materials_sheen");
        if (usesAnisotropy) used.push_back("KHR_materials_anisotropy");
        if (!used.empty()) { j.Key("extensionsUsed").Arr(); for (const std::string& u : used) j.Str(u); j.EndArr(); }
        j.Key("scene").Int(0);
        j.Key("scenes").Arr().Obj().Key("nodes").Arr();
        for (int r : roots) j.Int(r);
        j.EndArr().EndObj().EndArr();
        auto list = [&](const char* name, const std::vector<std::string>& items) {
            if (items.empty()) return;
            j.Key(name).Arr();
            for (const std::string& item : items) j.Raw(item);
            j.EndArr();
        };
        list("nodes", nodes);
        list("meshes", meshes);
        list("materials", materials);
        list("textures", textures);
        list("images", imageJson);
        list("skins", skins);
        list("cameras", cameras);
        list("animations", animations);
        list("accessors", accessors);
        list("bufferViews", views);
        j.Key("buffers").Arr().Obj().Key("byteLength").Int(static_cast<long long>(bin.size()));
        if (!binary) j.Key("uri").Str(UriOf(stem + L".bin"));
        j.EndObj().EndArr();
        if (usesLights) { j.Key("extensions").Obj().Key("KHR_lights_punctual").Obj().Key("lights").Arr(); for (const std::string& l : lights) j.Raw(l); j.EndArr().EndObj().EndObj(); }
        j.EndObj();

        if (binary) {
            std::string json = j.s;
            while (json.size() % 4) json += ' ';
            while (bin.size() % 4) bin += '\0';
            std::string file;
            auto put = [&](uint32_t v) { file.append(reinterpret_cast<const char*>(&v), 4); };
            put(0x46546C67u); put(2u); put(uint32_t(12 + 8 + json.size() + 8 + bin.size()));
            put(uint32_t(json.size())); put(0x4E4F534Au); file += json;
            put(uint32_t(bin.size())); put(0x004E4942u); file += bin;
            if (!WriteAll(path, file)) { error = L"the file could not be written"; return false; }
        } else {
            if (!WriteAll(path, j.s)) { error = L"the file could not be written"; return false; }
            if (!WriteAll(folder + L"\\" + stem + L".bin", bin)) { error = L"the .bin file could not be written"; return false; }
        }
        return true;
    }

    // ---- animation ----
    void WriteAnimation(const std::vector<char>& pulledOut) {
        const int frames = in.Frames();
        if (frames < 2) return;
        std::vector<float> times;
        for (int f = 0; f < frames; ++f) times.push_back(float(f / in.frameRate));
        const int timeAccessor = FloatAccessor(times, 1, true, 0);
        Out channels, samplers;
        channels.Arr(); samplers.Arr();
        int samplerCount = 0;
        auto sampler = [&](const std::vector<float>& values, int width) {
            samplers.Obj().Key("input").Int(timeAccessor).Key("interpolation").Str("LINEAR").Key("output").Int(FloatAccessor(values, width, false, 0)).EndObj();
            return samplerCount++;
        };
        auto channel = [&](int s, int node, const char* path) {
            channels.Obj().Key("sampler").Int(s).Key("target").Obj().Key("node").Int(node).Key("path").Str(path).EndObj().EndObj();
        };
        for (size_t i = 0; i < in.nodes.size(); ++i) {
            const Node& n = in.nodes[i];
            if (pulledOut[i]) continue;
            if (!n.track.empty() && n.track.size() >= size_t(frames) * 9) {
                std::vector<float> t, r, s;
                bool moves = false, turns = false, scales = false;
                double last[4] = {0, 0, 0, 1};
                for (int f = 0; f < frames; ++f) {
                    const double* v = &n.track[size_t(f) * 9];
                    for (int c = 0; c < 3; ++c) t.push_back(float(v[c] * k));
                    double q[4];
                    RotationOf(&v[3], n.rotationOrder, q);
                    if (f > 0 && q[0] * last[0] + q[1] * last[1] + q[2] * last[2] + q[3] * last[3] < 0) for (double& c : q) c = -c;   // the short way round
                    for (int c = 0; c < 4; ++c) { r.push_back(float(q[c])); last[c] = q[c]; }
                    for (int c = 0; c < 3; ++c) s.push_back(float(v[6 + c]));
                }
                for (int f = 1; f < frames; ++f) {
                    for (int c = 0; c < 3; ++c) { if (std::fabs(t[size_t(f) * 3 + size_t(c)] - t[size_t(c)]) > 1e-9) moves = true; if (std::fabs(s[size_t(f) * 3 + size_t(c)] - s[size_t(c)]) > 1e-9) scales = true; }
                    for (int c = 0; c < 4; ++c) if (std::fabs(r[size_t(f) * 4 + size_t(c)] - r[size_t(c)]) > 1e-9) turns = true;
                }
                if (moves) channel(sampler(t, 3), int(i), "translation");
                if (turns) channel(sampler(r, 4), int(i), "rotation");
                if (scales) channel(sampler(s, 3), int(i), "scale");
            }
            if (n.mesh >= 0 && size_t(n.mesh) < in.meshes.size()) {
                const Mesh& mesh = in.meshes[size_t(n.mesh)];
                bool animated = false;
                for (const Shape& s : mesh.shapes) if (s.track.size() >= size_t(frames)) animated = true;
                if (animated) {
                    std::vector<float> w;
                    for (int f = 0; f < frames; ++f) for (const Shape& s : mesh.shapes) w.push_back(float(s.track.size() >= size_t(frames) ? s.track[size_t(f)] : s.weight));
                    channel(sampler(w, 1), int(i), "weights");   // weights: one scalar per target and key
                }
            }
            if (!n.fieldOfView.empty() || !n.intensity.empty()) Tell(n.name + L": the animation of a camera lens or a light's strength is not written");
        }
        channels.EndArr(); samplers.EndArr();
        if (samplerCount == 0) return;
        Out a;
        a.Obj().Key("name").Str("Animation").Key("channels").Raw(channels.s).Key("samplers").Raw(samplers.s).EndObj();
        animations.push_back(a.s);
    }
};

}  // namespace

bool ExportGltf(const std::wstring& path, const Scene& scene, const GltfExportOptions& options, std::vector<std::wstring>& notes, std::wstring& error) {
    try {
        if (scene.nodes.empty()) { error = L"nothing to write"; return false; }
        Exporter exporter(scene, options, notes);
        return exporter.Run(path, error);
    } catch (const std::exception& e) {
        error = L"the export failed";
        (void)e;
        return false;
    }
}

}  // namespace xf
