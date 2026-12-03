#include "gltf_io.h"
#include "image_ops.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <unordered_map>

namespace xf {
namespace {

// ---- JSON ----
struct Json {
    enum Kind { kNull, kBool, kNumber, kText, kList, kObject } kind = kNull;
    bool flag = false;
    double number = 0;
    std::string text;
    std::vector<Json> list;
    std::vector<std::pair<std::string, Json>> members;
    const Json* Get(const char* key) const {
        if (kind != kObject) return nullptr;
        for (const auto& m : members) if (m.first == key) return &m.second;
        return nullptr;
    }
    double Num(const char* key, double fallback) const { const Json* v = Get(key); return v && v->kind == kNumber ? v->number : fallback; }
    int Int(const char* key, int fallback) const { const Json* v = Get(key); return v && v->kind == kNumber ? int(v->number) : fallback; }
    std::string Str(const char* key) const { const Json* v = Get(key); return v && v->kind == kText ? v->text : std::string(); }
    bool Has(const char* key) const { return Get(key) != nullptr; }
    size_t Size() const { return kind == kList ? list.size() : 0; }
    const Json* At(size_t i) const { return kind == kList && i < list.size() ? &list[i] : nullptr; }
};

struct Reader {
    const char* p;
    const char* end;
    int depth = 0;
    void Space() { while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p; }
    static void Utf8(std::string& out, unsigned c) {
        if (c < 0x80) out += char(c);
        else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 63)); }
        else if (c < 0x10000) { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 63)); out += char(0x80 | (c & 63)); }
        else { out += char(0xF0 | (c >> 18)); out += char(0x80 | ((c >> 12) & 63)); out += char(0x80 | ((c >> 6) & 63)); out += char(0x80 | (c & 63)); }
    }
    bool Hex4(unsigned& c) {
        c = 0;
        for (int i = 0; i < 4; ++i) {
            if (p >= end) return false;
            const char h = *p++;
            c = c * 16 + unsigned(h >= '0' && h <= '9' ? h - '0' : (h | 32) >= 'a' && (h | 32) <= 'f' ? (h | 32) - 'a' + 10 : 0);
        }
        return true;
    }
    bool Text(std::string& out) {
        if (p >= end || *p != '"') return false;
        ++p;
        while (p < end && *p != '"') {
            if (*p == '\\' && p + 1 < end) {
                ++p;
                const char e = *p++;
                switch (e) {
                    case 'n': out += '\n'; break; case 't': out += '\t'; break; case 'r': out += '\r'; break; case 'b': out += '\b'; break; case 'f': out += '\f'; break;
                    case 'u': {
                        unsigned c = 0;
                        if (!Hex4(c)) return false;
                        if (c >= 0xD800 && c < 0xDC00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                            p += 2;
                            unsigned low = 0;
                            if (!Hex4(low)) return false;
                            c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
                        }
                        Utf8(out, c);
                        break;
                    }
                    default: out += e;
                }
            } else out += *p++;
        }
        if (p >= end) return false;
        ++p;
        return true;
    }
    bool Value(Json& v) {
        if (++depth > 64) return false;
        struct Out { int& d; ~Out() { --d; } } out{depth};
        Space();
        if (p >= end) return false;
        if (*p == '{') {
            ++p; v.kind = Json::kObject;
            Space();
            if (p < end && *p == '}') { ++p; return true; }
            for (;;) {
                Space();
                std::string key;
                if (!Text(key)) return false;
                Space();
                if (p >= end || *p++ != ':') return false;
                Json member;
                if (!Value(member)) return false;
                v.members.emplace_back(std::move(key), std::move(member));
                Space();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == '}') { ++p; return true; }
                return false;
            }
        }
        if (*p == '[') {
            ++p; v.kind = Json::kList;
            Space();
            if (p < end && *p == ']') { ++p; return true; }
            for (;;) {
                Json item;
                if (!Value(item)) return false;
                v.list.push_back(std::move(item));
                Space();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == ']') { ++p; return true; }
                return false;
            }
        }
        if (*p == '"') { v.kind = Json::kText; return Text(v.text); }
        if (end - p >= 4 && !strncmp(p, "true", 4)) { v.kind = Json::kBool; v.flag = true; p += 4; return true; }
        if (end - p >= 5 && !strncmp(p, "false", 5)) { v.kind = Json::kBool; p += 5; return true; }
        if (end - p >= 4 && !strncmp(p, "null", 4)) { p += 4; return true; }
        char* after = nullptr;
        v.number = strtod(p, &after);
        if (after == p) return false;
        v.kind = Json::kNumber; p = after;
        return true;
    }
};

// ---- text and files ----
std::string Utf8Of(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), &out[0], n, nullptr, nullptr);
    return out;
}

std::wstring WideOf(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring out(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &out[0], n);
    return out;
}

bool ReadFile_(const std::wstring& path, std::string& out) {
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

bool WriteFile_(const std::wstring& path, const std::string& data) {
    std::ofstream f(path.c_str(), std::ios::binary | std::ios::trunc);
    return f && f.write(data.data(), std::streamsize(data.size()));
}

std::string PercentDecoded(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() + 0 && isxdigit(static_cast<unsigned char>(s[i + 1])) && isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            out += char(strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else out += s[i];
    }
    return out;
}

bool Base64(const std::string& in, size_t from, std::string& out) {
    static int table[256];
    static bool made = false;
    if (!made) {
        for (int& t : table) t = -1;
        const char* letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; ++i) table[static_cast<unsigned char>(letters[i])] = i;
        made = true;
    }
    unsigned bits = 0;
    int count = 0;
    out.reserve((in.size() - from) * 3 / 4);
    for (size_t i = from; i < in.size(); ++i) {
        const int v = table[static_cast<unsigned char>(in[i])];
        if (v < 0) continue;   // padding, line breaks
        bits = (bits << 6) | unsigned(v);
        if (++count == 4) { out += char(bits >> 16); out += char(bits >> 8); out += char(bits); bits = 0; count = 0; }
    }
    if (count == 3) { out += char(bits >> 10); out += char(bits >> 2); }
    else if (count == 2) out += char(bits >> 4);
    return true;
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

std::wstring Safe(const std::string& name, const std::wstring& fallback) {
    std::wstring out;
    for (wchar_t c : WideOf(name)) out += (iswalnum(c) || c == L'_' || c == L'-' || c == L'.') ? c : L'_';
    return out.empty() ? fallback : out;
}

// ---- the file's data ----
struct Importer {
    const std::wstring path;
    Scene& out;
    std::vector<std::wstring>& notes;
    Json root;
    std::string glbBin;
    bool hasGlbBin = false;
    std::map<int, std::string> buffers;         // loaded buffers by index
    std::set<int> failedBuffers;
    std::map<int, std::wstring> images;          // written or found picture files by image index
    std::set<std::string> told;
    double scale = 10.0;                         // metres -> Softimage units

    Importer(const std::wstring& p, Scene& o, std::vector<std::wstring>& n) : path(p), out(o), notes(n) {}

    void Tell(const std::string& what) { if (told.insert(what).second) notes.push_back(L"glTF: " + WideOf(what)); }

    bool Load(std::wstring& error) {
        std::string file;
        if (!ReadFile_(path, file)) { error = L"the file could not be read"; return false; }
        std::string text;
        if (file.size() >= 12 && std::memcmp(file.data(), "glTF", 4) == 0) {   // binary container
            uint32_t version = 0, length = 0;
            std::memcpy(&version, file.data() + 4, 4); std::memcpy(&length, file.data() + 8, 4);
            if (version != 2) { error = L"only glTF 2.0 files are read"; return false; }
            size_t at = 12;
            const size_t stop = (std::min)(size_t(length), file.size());
            while (at + 8 <= stop) {
                uint32_t size = 0, type = 0;
                std::memcpy(&size, file.data() + at, 4); std::memcpy(&type, file.data() + at + 4, 4);
                at += 8;
                if (size > stop - at) { error = L"the file is cut short"; return false; }
                if (type == 0x4E4F534Au && text.empty()) text.assign(file.data() + at, size);
                else if (type == 0x004E4942u && !hasGlbBin) { glbBin.assign(file.data() + at, size); hasGlbBin = true; }
                at += (size + 3u) & ~3u;
            }
            if (text.empty()) { error = L"the file has no JSON chunk"; return false; }
        } else text = std::move(file);
        size_t start = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
        Reader reader{text.data() + start, text.data() + text.size()};
        if (!reader.Value(root) || root.kind != Json::kObject) { error = L"not a glTF file (the JSON could not be read)"; return false; }
        const Json* asset = root.Get("asset");
        if (!asset || asset->Str("version").compare(0, 2, "2.") != 0) { error = L"only glTF 2.0 files are read"; return false; }
        if (const Json* required = root.Get("extensionsRequired"))
            for (const Json& e : required->list) {
                const std::string name = e.text;
                if (name == "KHR_draco_mesh_compression" || name == "EXT_meshopt_compression" || name == "KHR_mesh_quantization") {
                    if (name == "KHR_mesh_quantization") continue;   // only widens the component types read below
                    error = L"the file is compressed with " + WideOf(name) + L", which is not supported";
                    return false;
                }
            }
        return true;
    }

    // ---- accessors ----
    const std::string* Buffer(int index) {
        const auto found = buffers.find(index);
        if (found != buffers.end()) return &found->second;
        if (failedBuffers.count(index)) return nullptr;
        const Json* list = root.Get("buffers");
        const Json* b = list ? list->At(size_t(index)) : nullptr;
        std::string data;
        bool ok = false;
        if (b) {
            const std::string uri = b->Str("uri");
            if (uri.empty()) { if (index == 0 && hasGlbBin) { data = glbBin; ok = true; } }
            else if (uri.compare(0, 5, "data:") == 0) { const size_t comma = uri.find(','); if (comma != std::string::npos) ok = Base64(uri, comma + 1, data); }
            else ok = ReadFile_(FolderOf(path) + L"\\" + WideOf(PercentDecoded(uri)), data);
        }
        if (!ok) { failedBuffers.insert(index); Tell("buffer " + std::to_string(index) + " could not be read"); return nullptr; }
        return &(buffers[index] = std::move(data));
    }

    bool ViewBytes(int view, const std::string*& data, size_t& offset, size_t& length, size_t& stride) {
        const Json* list = root.Get("bufferViews");
        const Json* v = list ? list->At(size_t(view)) : nullptr;
        if (!v) return false;
        data = Buffer(v->Int("buffer", -1));
        if (!data) return false;
        offset = size_t(v->Num("byteOffset", 0));
        length = size_t(v->Num("byteLength", 0));
        stride = size_t(v->Num("byteStride", 0));
        return offset <= data->size() && length <= data->size() - offset;
    }

    static int Components(const std::string& type) {
        if (type == "SCALAR") return 1; if (type == "VEC2") return 2; if (type == "VEC3") return 3; if (type == "VEC4") return 4;
        if (type == "MAT2") return 4; if (type == "MAT3") return 9; if (type == "MAT4") return 16;
        return 0;
    }

    static size_t TypeSize(int component) {
        switch (component) { case 5120: case 5121: return 1; case 5122: case 5123: return 2; case 5125: case 5126: return 4; default: return 0; }
    }

    static double One(const unsigned char* b, int component, bool normalized) {
        switch (component) {
            case 5120: { const int8_t v = int8_t(b[0]); return normalized ? (std::max)(v / 127.0, -1.0) : v; }
            case 5121: return normalized ? b[0] / 255.0 : b[0];
            case 5122: { int16_t v; std::memcpy(&v, b, 2); return normalized ? (std::max)(v / 32767.0, -1.0) : v; }
            case 5123: { uint16_t v; std::memcpy(&v, b, 2); return normalized ? v / 65535.0 : v; }
            case 5125: { uint32_t v; std::memcpy(&v, b, 4); return v; }
            default: { float v; std::memcpy(&v, b, 4); return v; }
        }
    }

    // The accessor's values as numbers (`width` per element), sparse changes included.
    bool Read(int index, std::vector<double>& values, int& width, size_t& count) {
        const Json* list = root.Get("accessors");
        const Json* a = list ? list->At(size_t(index)) : nullptr;
        if (!a) return false;
        width = Components(a->Str("type"));
        const int component = a->Int("componentType", 0);
        const size_t size = TypeSize(component);
        count = size_t(a->Num("count", 0));
        const Json* nm = a->Get("normalized");
        const bool normalized = nm && nm->flag;
        if (!width || !size || count > 100000000u) return false;
        values.assign(count * size_t(width), 0.0);
        if (a->Has("bufferView")) {
            const std::string* data = nullptr;
            size_t offset = 0, length = 0, stride = 0;
            if (!ViewBytes(a->Int("bufferView", -1), data, offset, length, stride)) return false;
            offset += size_t(a->Num("byteOffset", 0));
            const size_t element = size * size_t(width) + (width == 1 ? 0 : 0);
            if (!stride) stride = element;
            if (count && (offset + (count - 1) * stride + element > data->size())) return false;
            const unsigned char* base = reinterpret_cast<const unsigned char*>(data->data());
            for (size_t i = 0; i < count; ++i)
                for (int k = 0; k < width; ++k) values[i * size_t(width) + size_t(k)] = One(base + offset + i * stride + size_t(k) * size, component, normalized);
        }
        if (const Json* sparse = a->Get("sparse")) {
            const size_t changed = size_t(sparse->Num("count", 0));
            const Json* ix = sparse->Get("indices");
            const Json* vx = sparse->Get("values");
            if (!ix || !vx) return false;
            const std::string *id = nullptr, *vd = nullptr;
            size_t io = 0, il = 0, is = 0, vo = 0, vl = 0, vs = 0;
            if (!ViewBytes(ix->Int("bufferView", -1), id, io, il, is) || !ViewBytes(vx->Int("bufferView", -1), vd, vo, vl, vs)) return false;
            io += size_t(ix->Num("byteOffset", 0)); vo += size_t(vx->Num("byteOffset", 0));
            const int ic = ix->Int("componentType", 5125);
            const size_t isz = TypeSize(ic);
            if (!isz || io + changed * isz > id->size() || vo + changed * size * size_t(width) > vd->size()) return false;
            for (size_t i = 0; i < changed; ++i) {
                const size_t at = size_t(One(reinterpret_cast<const unsigned char*>(id->data()) + io + i * isz, ic, false));
                if (at >= count) continue;
                for (int k = 0; k < width; ++k) values[at * size_t(width) + size_t(k)] = One(reinterpret_cast<const unsigned char*>(vd->data()) + vo + (i * size_t(width) + size_t(k)) * size, component, normalized);
            }
        }
        return true;
    }

    // ---- pictures ----
    std::wstring ImageFile(int image) {
        const auto known = images.find(image);
        if (known != images.end()) return known->second;
        std::wstring result;
        const Json* list = root.Get("images");
        const Json* im = list ? list->At(size_t(image)) : nullptr;
        if (im) {
            const std::string uri = im->Str("uri"), mime = im->Str("mimeType");
            if (!uri.empty() && uri.compare(0, 5, "data:") != 0) {
                result = FolderOf(path) + L"\\" + WideOf(PercentDecoded(uri));
                for (wchar_t& c : result) if (c == L'/') c = L'\\';
            } else {
                std::string bytes, kind = mime;
                if (!uri.empty()) {   // a data URI
                    const size_t comma = uri.find(','), semi = uri.find(';');
                    if (comma != std::string::npos) {
                        if (kind.empty() && uri.size() > 5 && semi != std::string::npos) kind = uri.substr(5, semi - 5);
                        Base64(uri, comma + 1, bytes);
                    }
                } else if (im->Has("bufferView")) {
                    const std::string* data = nullptr;
                    size_t offset = 0, length = 0, stride = 0;
                    if (ViewBytes(im->Int("bufferView", -1), data, offset, length, stride)) bytes.assign(*data, offset, length);
                }
                const char* extension = kind == "image/jpeg" ? ".jpg" : kind == "image/webp" ? ".webp" : kind == "image/ktx2" ? ".ktx2" : ".png";
                if (bytes.empty()) Tell("picture " + std::to_string(image) + " has no data");
                else {
                    std::wstring folder = path + L"_textures";
                    CreateDirectoryW(folder.c_str(), nullptr);
                    std::wstring file = folder + L"\\" + Safe(im->Str("name"), StemOf(path) + L"_image" + std::to_wstring(image)) + WideOf(extension);
                    // a picture named after itself with its type already in the name keeps one extension
                    const std::wstring ext = WideOf(extension);
                    const size_t twice = file.rfind(ext);
                    if (twice != std::wstring::npos && twice > ext.size() && file.compare(twice - ext.size(), ext.size(), ext) == 0) file.erase(twice);
                    // the same name for another picture gets its number
                    const DWORD a = GetFileAttributesW(file.c_str());
                    if (a != INVALID_FILE_ATTRIBUTES) {
                        std::string existing;
                        if (!ReadFile_(file, existing) || existing != bytes) {
                            const size_t dot = file.find_last_of(L'.');
                            file = file.substr(0, dot) + L"_" + std::to_wstring(image) + file.substr(dot);
                        }
                    }
                    if (WriteFile_(file, bytes)) result = file;
                    else Tell("a picture could not be written to " + Utf8Of(file));
                }
            }
        }
        if (!result.empty()) {
            const std::wstring lower = [&] { std::wstring l = result; for (wchar_t& c : l) c = towlower(c); return l; }();
            if (lower.size() > 5 && (lower.compare(lower.size() - 5, 5, L".webp") == 0 || lower.compare(lower.size() - 5, 5, L".ktx2") == 0))
                Tell("picture " + Utf8Of(result) + " is a type Softimage cannot read (webp and ktx2 are not supported)");
        }
        return images[image] = result;
    }

    // KHR_texture_transform: u' = cos * sx * u + sin * sy * v + ox, v' = -sin * sx * u + cos * sy * v + oy (on the file's UVs, V down)
    struct UvTransform { bool on = false; double a = 1, b = 0, c = 0, d = 0, e = 1, f = 0; };
    std::map<int, UvTransform> uvOf;   // out.materials index -> the transform of its pictures
    UvTransform lastTransform;         // that of the picture TextureFile read last

    static bool Same(const UvTransform& x, const UvTransform& y) {
        return x.on == y.on && std::fabs(x.a - y.a) < 1e-9 && std::fabs(x.b - y.b) < 1e-9 && std::fabs(x.c - y.c) < 1e-9 && std::fabs(x.d - y.d) < 1e-9 && std::fabs(x.e - y.e) < 1e-9 && std::fabs(x.f - y.f) < 1e-9;
    }

    // The picture a glTF texture refers to; texCoord sets above 0 are noted.
    std::wstring TextureFile(const Json* info) {
        lastTransform = UvTransform();
        if (!info) return std::wstring();
        const int index = info->Int("index", -1);
        const Json* list = root.Get("textures");
        const Json* t = list ? list->At(size_t(index)) : nullptr;
        if (!t) return std::wstring();
        int source = t->Int("source", -1);
        if (source < 0) {   // a texture whose picture comes by an extension
            if (const Json* ext = t->Get("extensions")) for (const auto& e : ext->members) if (e.second.Has("source")) { source = e.second.Int("source", -1); break; }
        }
        if (info->Int("texCoord", 0) != 0) Tell("a picture uses a second UV set; the first is used");
        if (const Json* ext = info->Get("extensions"))
            if (const Json* tr = ext->Get("KHR_texture_transform")) {
                double o[2] = {0, 0}, sc[2] = {1, 1};
                if (const Json* f = tr->Get("offset")) for (int k = 0; k < 2 && size_t(k) < f->Size(); ++k) o[k] = f->list[size_t(k)].number;
                if (const Json* f = tr->Get("scale")) for (int k = 0; k < 2 && size_t(k) < f->Size(); ++k) sc[k] = f->list[size_t(k)].number;
                const double r = tr->Num("rotation", 0.0), cs = std::cos(r), sn = std::sin(r);
                lastTransform.on = true;
                lastTransform.a = cs * sc[0]; lastTransform.b = sn * sc[1]; lastTransform.c = o[0];
                lastTransform.d = -sn * sc[0]; lastTransform.e = cs * sc[1]; lastTransform.f = o[1];
                if (tr->Has("texCoord")) Tell("a texture transform names another UV set: the first is used");
            }
        return source >= 0 ? ImageFile(source) : std::wstring();
    }

    // ---- materials ----
    int defaultMaterial = -1;
    std::vector<int> materialIndex;   // glTF material -> out.materials
    std::map<std::string, int> materialBySignature;
    int mergedMaterials = 0;

    int DefaultMaterial() {
        if (defaultMaterial >= 0) return defaultMaterial;
        Material m;
        m.name = L"glTF_default";
        m.linear = true;
        m.colour[0] = m.colour[1] = m.colour[2] = 1.0f;
        m.metallic = 1.0f; m.roughness = 1.0f;
        defaultMaterial = int(out.materials.size());
        out.materials.push_back(m);
        return defaultMaterial;
    }

    int MaterialOf(int index) {
        const Json* list = root.Get("materials");
        const Json* g = list ? list->At(size_t(index)) : nullptr;
        if (!g) return DefaultMaterial();
        if (materialIndex.size() <= size_t(index)) materialIndex.resize(size_t(index) + 1, -2);
        if (materialIndex[size_t(index)] != -2) return materialIndex[size_t(index)];
        Material m;
        m.linear = true;
        m.name = WideOf(g->Str("name"));
        if (m.name.empty()) m.name = L"Material_" + std::to_wstring(index);
        m.metallic = 1.0f; m.roughness = 1.0f;   // glTF's defaults
        UvTransform chosen;
        bool haveChosen = false, mismatch = false;
        auto picture = [&](const Json* info, int map) {   // the picture, and its UV transform among the material's
            m.maps[map] = TextureFile(info);
            if (m.maps[map].empty()) return;
            const UvTransform t = lastTransform;
            if (!haveChosen) { chosen = t; haveChosen = true; }
            else if (!Same(chosen, t)) { mismatch = true; if (map == MapBaseColour) chosen = t; }
        };
        m.colour[0] = m.colour[1] = m.colour[2] = 1.0f;
        if (const Json* pbr = g->Get("pbrMetallicRoughness")) {
            if (const Json* f = pbr->Get("baseColorFactor")) {
                for (int k = 0; k < 3 && size_t(k) < f->Size(); ++k) m.colour[k] = float(f->list[size_t(k)].number);
                if (f->Size() > 3) m.opacity = float(f->list[3].number);
            }
            m.metallic = float(pbr->Num("metallicFactor", 1.0));
            m.roughness = float(pbr->Num("roughnessFactor", 1.0));
            picture(pbr->Get("baseColorTexture"), MapBaseColour);
            picture(pbr->Get("metallicRoughnessTexture"), MapPacked);
            // The slot is for a picture packed with occlusion in red, roughness in green and metallic in blue. A greyscale picture
            // there (some exporters put a plain roughness picture in it) would give metallic its roughness: it is roughness only.
            if (!m.maps[MapPacked].empty() && IsGreyscale(m.maps[MapPacked])) {
                m.maps[MapRoughness] = m.maps[MapPacked];
                m.maps[MapPacked].clear();
                if (!pbr->Has("metallicFactor")) m.metallic = 0.0f;
                Tell("the metallic-roughness picture of " + Utf8Of(m.name) + " is greyscale: used as a roughness picture only");
            }
        }
        const Json* normal = g->Get("normalTexture");
        picture(normal, MapNormal);
        if (normal) m.normalScale = float(normal->Num("scale", 1.0));
        const Json* occlusion = g->Get("occlusionTexture");
        picture(occlusion, MapOcclusion);
        if (occlusion) m.occlusionStrength = float(occlusion->Num("strength", 1.0));
        picture(g->Get("emissiveTexture"), MapEmission);
        float glow = 1.0f;
        const Json* extensions = g->Get("extensions");
        if (const Json* f = g->Get("emissiveFactor")) for (int k = 0; k < 3 && size_t(k) < f->Size(); ++k) m.emission[k] = float(f->list[size_t(k)].number);
        const std::string mode = g->Str("alphaMode");
        m.alphaMode = mode == "MASK" ? 1 : mode == "BLEND" ? 2 : 0;
        m.alphaCutoff = float(g->Num("alphaCutoff", 0.5));
        if (extensions) {
            if (const Json* e = extensions->Get("KHR_materials_emissive_strength")) glow = float(e->Num("emissiveStrength", 1.0));
            if (const Json* e = extensions->Get("KHR_materials_ior")) m.ior = float(e->Num("ior", 1.5));
            else m.ior = 1.5f;
            if (const Json* e = extensions->Get("KHR_materials_transmission")) {
                m.transmission = float(e->Num("transmissionFactor", 0.0));
                if (e->Has("transmissionTexture")) Tell("transmission pictures are not read");
            }
            if (const Json* e = extensions->Get("KHR_materials_specular")) {
                m.specularFactor = float(e->Num("specularFactor", 1.0));
                if (const Json* c = e->Get("specularColorFactor")) for (int k = 0; k < 3 && size_t(k) < c->Size(); ++k) m.specularColour[k] = float(c->list[size_t(k)].number);
                if (e->Has("specularTexture") || e->Has("specularColorTexture")) Tell("specular pictures are not read");
            }
            if (const Json* e = extensions->Get("KHR_materials_clearcoat")) {
                m.coat = float(e->Num("clearcoatFactor", 0.0));
                m.coatRoughness = float(e->Num("clearcoatRoughnessFactor", 0.0));
                if (e->Has("clearcoatTexture") || e->Has("clearcoatRoughnessTexture") || e->Has("clearcoatNormalTexture")) Tell("clearcoat pictures are not read");
            }
            if (const Json* e = extensions->Get("KHR_materials_sheen")) {
                float colour[3] = {0, 0, 0};
                if (const Json* c = e->Get("sheenColorFactor")) for (int k = 0; k < 3 && size_t(k) < c->Size(); ++k) colour[k] = float(c->list[size_t(k)].number);
                if (colour[0] + colour[1] + colour[2] > 0.0f) { m.sheen = 1.0f; for (int k = 0; k < 3; ++k) m.sheenColour[k] = colour[k]; }
                m.sheenRoughness = float(e->Num("sheenRoughnessFactor", 0.0));
                if (e->Has("sheenColorTexture") || e->Has("sheenRoughnessTexture")) Tell("sheen pictures are not read");
            }
            if (const Json* e = extensions->Get("KHR_materials_anisotropy")) {
                m.anisotropy = float(e->Num("anisotropyStrength", 0.0));
                m.anisotropyRotation = float(e->Num("anisotropyRotation", 0.0) / 6.283185307179586);
                if (e->Has("anisotropyTexture")) Tell("anisotropy pictures are not read");
            }
            for (const auto& e : extensions->members) {
                if (e.first == "KHR_materials_clearcoat" || e.first == "KHR_materials_sheen" || e.first == "KHR_materials_anisotropy" || e.first == "KHR_materials_emissive_strength" || e.first == "KHR_materials_ior" || e.first == "KHR_materials_transmission" || e.first == "KHR_materials_specular" || e.first == "KHR_materials_unlit" || e.first == "KHR_texture_transform") continue;
                Tell("material extension " + e.first + " is not carried (" + Utf8Of(m.name) + ")");
            }
        } else m.ior = 1.5f;
        for (float& c : m.emission) c *= glow;
        m.specular = 0.5f;   // Cycles' level for the glTF default
        // materials alike but for their names are one (a file with hundreds of copies would otherwise make hundreds of materials)
        std::string signature;
        {
            char text[512];
            snprintf(text, sizeof text, "%.6g %.6g %.6g|%.6g %.6g %.6g|%.6g %.6g %.6g %.6g %.6g %.6g|%d %.6g %.6g %.6g|%.6g %.6g %.6g %.6g|%d %.6g %.6g %.6g %.6g %.6g %.6g",
                     m.colour[0], m.colour[1], m.colour[2], m.emission[0], m.emission[1], m.emission[2], m.metallic, m.roughness, m.specular, m.opacity, m.transmission, m.ior,
                     m.alphaMode, m.alphaCutoff, m.normalScale, m.occlusionStrength, m.specularFactor, m.specularColour[0], m.specularColour[1], m.specularColour[2],
                     chosen.on ? 1 : 0, chosen.a, chosen.b, chosen.c, chosen.d, chosen.e, chosen.f);
            char layers[256];
            snprintf(layers, sizeof layers, "|%.6g %.6g|%.6g %.6g %.6g %.6g %.6g|%.6g %.6g", m.coat, m.coatRoughness, m.sheen, m.sheenRoughness, m.sheenColour[0], m.sheenColour[1], m.sheenColour[2], m.anisotropy, m.anisotropyRotation);
            signature = std::string(text) + layers;
            for (int i = 0; i < MapCount; ++i) signature += "|" + Utf8Of(m.maps[i]);
        }
        const auto alike = materialBySignature.find(signature);
        if (alike != materialBySignature.end()) {
            if (++mergedMaterials == 1) Tell("materials that are alike apart from their names are made once");
            return materialIndex[size_t(index)] = alike->second;
        }
        const int at = int(out.materials.size());
        out.materials.push_back(m);
        materialBySignature[signature] = at;
        if (chosen.on) uvOf[at] = chosen;   // tiling and the like: worked into the UVs of the polygons with this material
        if (mismatch) Tell("the pictures of " + Utf8Of(m.name) + " have different texture transforms: the base colour's is used for all of them");
        return materialIndex[size_t(index)] = at;
    }

    // ---- meshes ----
    struct Key {
        float p[3];
        bool operator==(const Key& o) const { return std::memcmp(p, o.p, sizeof p) == 0; }
    };
    struct KeyHash {
        size_t operator()(const Key& k) const {
            uint32_t a[3];
            std::memcpy(a, k.p, sizeof a);
            return size_t((uint64_t(a[0]) * 73856093u) ^ (uint64_t(a[1]) * 19349663u) ^ (uint64_t(a[2]) * 83492791u));
        }
    };

    std::vector<int> meshOut;                        // glTF mesh -> out.meshes, for the meshes that can be shared (-2: not made yet, -1: failed)
    std::vector<std::vector<int>> meshMaterials;     // glTF mesh -> the materials of its slots

    bool HasTargets(int index) {
        const Json* list = root.Get("meshes");
        const Json* g = list ? list->At(size_t(index)) : nullptr;
        const Json* primitives = g ? g->Get("primitives") : nullptr;
        if (primitives) for (const Json& p : primitives->list) if (p.Has("targets")) return true;
        return false;
    }

    // A mesh shared by nodes: skinned or morphed ones are built for their own node (BuildMesh).
    int MeshOf(int index) {
        if (meshOut.size() <= size_t(index)) { meshOut.resize(size_t(index) + 1, -2); meshMaterials.resize(size_t(index) + 1); }
        if (meshOut[size_t(index)] != -2) return meshOut[size_t(index)];
        return meshOut[size_t(index)] = BuildMesh(index, -1, nullptr, nullptr, meshMaterials[size_t(index)]);
    }

    // `skin` >= 0: the mesh is skinned by it; `world` is then its node's world transform, which the glTF skinning ignores, and the
    // positions are given in the node's own space so that the node's transform carries them to where the file puts them.
    // `nodeWeights`: the node's morph target weights, if it has its own.
    int BuildMesh(int index, int skin, const Matrix* world, const std::vector<double>* nodeWeights, std::vector<int>& slots) {
        const Json* list = root.Get("meshes");
        const Json* g = list ? list->At(size_t(index)) : nullptr;
        const Json* primitives = g ? g->Get("primitives") : nullptr;
        if (!primitives) return -1;
        Mesh mesh;
        Matrix inverse;
        if (world) { inverse = Inverse(*world); mesh.bind = *world; }
        auto place = [&](const double p[3], double q[3]) {   // a point of the file's space into the node's
            for (int r = 0; r < 3; ++r) q[r] = inverse.m[r][0] * p[0] + inverse.m[r][1] * p[1] + inverse.m[r][2] * p[2] + inverse.m[r][3];
        };
        auto turn = [&](const double d[3], double q[3]) {   // a direction (a morph offset)
            for (int r = 0; r < 3; ++r) q[r] = inverse.m[r][0] * d[0] + inverse.m[r][1] * d[1] + inverse.m[r][2] * d[2];
        };
        auto turnNormal = [&](const double n[3], double q[3]) {   // normals follow the transpose of the node's matrix
            if (!world) { q[0] = n[0]; q[1] = n[1]; q[2] = n[2]; return; }
            for (int r = 0; r < 3; ++r) q[r] = world->m[0][r] * n[0] + world->m[1][r] * n[1] + world->m[2][r] * n[2];
            const double l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
            if (l > 0) for (int r = 0; r < 3; ++r) q[r] /= l;
        };
        std::unordered_map<Key, int, KeyHash> welded;
        std::map<int, int> slotOf;   // material (glTF index, -1 none) -> slot
        bool anyUv1 = false, anyColour = false;
        struct Part {
            std::vector<int> vertices; std::vector<uint32_t> triangles;
            std::vector<double> normals, uv0, uv1, colour, joints, weights, joints1, weights1;
            std::vector<std::vector<double>> targets;
            int cw = 0, slot = 0;
            bool hasNormal = false, hasUv0 = false, hasUv1 = false;
        };
        std::vector<Part> parts;
        slots.clear();
        for (size_t pi = 0; pi < primitives->Size(); ++pi) {
            const Json& prim = primitives->list[pi];
            const Json* attributes = prim.Get("attributes");
            const int mode = prim.Int("mode", 4);
            if (!attributes || !attributes->Has("POSITION")) continue;
            if (mode < 4) { Tell("points and lines are not imported (mesh " + std::to_string(index) + ")"); continue; }
            if (const Json* ext = prim.Get("extensions")) {
                if (ext->Has("KHR_draco_mesh_compression")) { Tell("a Draco compressed mesh was left out"); continue; }
                if (ext->Has("KHR_materials_variants")) Tell("material variants are not carried: the default material is used");
            }
            std::vector<double> position;
            int width = 0;
            size_t count = 0;
            if (!Read(attributes->Int("POSITION", -1), position, width, count) || width != 3) { Tell("a mesh has positions that cannot be read"); continue; }
            Part part;
            auto optional = [&](const char* name, std::vector<double>& values, int expected, bool& present) {
                present = false;
                if (!attributes->Has(name)) return;
                int w = 0;
                size_t n = 0;
                if (Read(attributes->Int(name, -1), values, w, n) && n == count && (w == expected || (expected == 4 && w == 3))) { present = true; if (expected == 4) part.cw = w; }
            };
            optional("NORMAL", part.normals, 3, part.hasNormal);
            optional("TEXCOORD_0", part.uv0, 2, part.hasUv0);
            optional("TEXCOORD_1", part.uv1, 2, part.hasUv1);
            bool hasColour = false;
            optional("COLOR_0", part.colour, 4, hasColour);
            if (!hasColour) part.colour.clear();
            anyUv1 = anyUv1 || part.hasUv1;
            anyColour = anyColour || hasColour;
            if (skin >= 0) {
                bool a = false, b = false, c = false, d = false;
                std::vector<double> j0, w0, j1, w1;
                auto section = [&](const char* name, std::vector<double>& values, bool& present) {
                    present = false;
                    int w = 0;
                    size_t n = 0;
                    if (attributes->Has(name) && Read(attributes->Int(name, -1), values, w, n) && n == count && w == 4) present = true;
                };
                section("JOINTS_0", j0, a); section("WEIGHTS_0", w0, b); section("JOINTS_1", j1, c); section("WEIGHTS_1", w1, d);
                if (a && b) { part.joints = std::move(j0); part.weights = std::move(w0); }
                if (c && d) { part.joints1 = std::move(j1); part.weights1 = std::move(w1); }
            }
            if (const Json* targets = prim.Get("targets")) {
                for (const Json& t : targets->list) {
                    std::vector<double> delta;
                    int w = 0;
                    size_t n = 0;
                    if (t.Has("POSITION") && Read(t.Int("POSITION", -1), delta, w, n) && n == count && w == 3) part.targets.push_back(std::move(delta));
                    else part.targets.emplace_back();
                }
            }
            // the triangles
            std::vector<uint32_t> index_;
            if (prim.Has("indices")) {
                std::vector<double> raw;
                int w = 0;
                size_t n = 0;
                if (!Read(prim.Int("indices", -1), raw, w, n)) { Tell("a mesh has indices that cannot be read"); continue; }
                index_.reserve(n);
                for (double v : raw) index_.push_back(uint32_t(v));
            } else { index_.resize(count); for (size_t i = 0; i < count; ++i) index_[i] = uint32_t(i); }
            for (uint32_t v : index_) if (v >= count) { index_.clear(); Tell("a mesh has an index out of range"); break; }
            if (mode == 4) { for (size_t i = 0; i + 2 < index_.size(); i += 3) { part.triangles.push_back(index_[i]); part.triangles.push_back(index_[i + 1]); part.triangles.push_back(index_[i + 2]); } }
            else if (mode == 5) {
                for (size_t i = 0; i + 2 < index_.size(); ++i) {
                    if (i & 1) { part.triangles.push_back(index_[i + 1]); part.triangles.push_back(index_[i]); part.triangles.push_back(index_[i + 2]); }
                    else { part.triangles.push_back(index_[i]); part.triangles.push_back(index_[i + 1]); part.triangles.push_back(index_[i + 2]); }
                }
            } else {
                for (size_t i = 1; i + 1 < index_.size(); ++i) { part.triangles.push_back(index_[0]); part.triangles.push_back(index_[i]); part.triangles.push_back(index_[i + 1]); }
            }
            // one vertex per place (the corners keep their own normals and UVs)
            part.vertices.resize(count);
            for (size_t i = 0; i < count; ++i) {
                const double file[3] = {position[i * 3] * scale, position[i * 3 + 1] * scale, position[i * 3 + 2] * scale};
                double own[3];
                if (world) place(file, own); else { own[0] = file[0]; own[1] = file[1]; own[2] = file[2]; }
                Key k{{float(own[0]), float(own[1]), float(own[2])}};
                const auto found = welded.find(k);
                if (found != welded.end()) part.vertices[i] = found->second;
                else {
                    const int at = int(mesh.positions.size() / 3);
                    welded.emplace(k, at);
                    mesh.positions.push_back(k.p[0]); mesh.positions.push_back(k.p[1]); mesh.positions.push_back(k.p[2]);
                    part.vertices[i] = at;
                }
            }
            const int material = prim.Has("material") ? prim.Int("material", -1) : -1;
            const auto slot = slotOf.find(material);
            if (slot == slotOf.end()) {
                part.slot = int(slots.size());
                slotOf[material] = part.slot;
                slots.push_back(material >= 0 ? MaterialOf(material) : DefaultMaterial());
            } else part.slot = slot->second;
            part.cw = hasColour && count ? int(part.colour.size() / count) : 0;
            if (!part.hasNormal) part.normals = position;   // without normals the positions are kept, for each triangle's own normal below
            parts.push_back(std::move(part));
        }
        if (parts.empty()) return -1;

        Layer uv0, uv1, colour;
        uv0.name = L"Texture_Projection"; uv1.name = L"UV1"; colour.name = L"Col";
        for (const Part& part : parts) {
            for (size_t t = 0; t + 2 < part.triangles.size(); t += 3) {
                const uint32_t c[3] = {part.triangles[t], part.triangles[t + 1], part.triangles[t + 2]};
                const int v[3] = {part.vertices[c[0]], part.vertices[c[1]], part.vertices[c[2]]};
                if (v[0] == v[1] || v[1] == v[2] || v[0] == v[2]) continue;   // collapsed by welding
                // a triangle's own normal where the file gave none
                double flat[3] = {0, 0, 0};
                if (!part.hasNormal) {
                    const double* a = &part.normals[size_t(c[0]) * 3];
                    const double* b = &part.normals[size_t(c[1]) * 3];
                    const double* d = &part.normals[size_t(c[2]) * 3];
                    const double e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {d[0] - a[0], d[1] - a[1], d[2] - a[2]};
                    flat[0] = e1[1] * e2[2] - e1[2] * e2[1]; flat[1] = e1[2] * e2[0] - e1[0] * e2[2]; flat[2] = e1[0] * e2[1] - e1[1] * e2[0];
                    const double length = std::sqrt(flat[0] * flat[0] + flat[1] * flat[1] + flat[2] * flat[2]);
                    if (length > 0) for (double& f : flat) f /= length;
                }
                mesh.polygonSizes.push_back(3);
                mesh.polygonMaterials.push_back(part.slot);
                const auto moved = uvOf.find(slots[size_t(part.slot)]);
                for (int k = 0; k < 3; ++k) {
                    mesh.cornerVertices.push_back(v[k]);
                    const size_t i = c[k];
                    const double given[3] = {part.hasNormal ? part.normals[i * 3] : flat[0], part.hasNormal ? part.normals[i * 3 + 1] : flat[1], part.hasNormal ? part.normals[i * 3 + 2] : flat[2]};
                    double own[3];
                    turnNormal(given, own);
                    for (int j = 0; j < 3; ++j) mesh.normals.push_back(float(own[j]));
                    double u = part.hasUv0 ? part.uv0[i * 2] : 0.0, w = part.hasUv0 ? part.uv0[i * 2 + 1] : 0.0;
                    if (moved != uvOf.end() && part.hasUv0) {   // KHR_texture_transform
                        const UvTransform& t = moved->second;
                        const double nu = t.a * u + t.b * w + t.c, nw = t.d * u + t.e * w + t.f;
                        u = nu; w = nw;
                    }
                    uv0.values.push_back(float(u));
                    uv0.values.push_back(part.hasUv0 ? 1.0f - float(w) : 0.0f);   // glTF's V runs down
                    uv0.values.push_back(0.0f);
                    if (anyUv1) {
                        uv1.values.push_back(part.hasUv1 ? float(part.uv1[i * 2]) : 0.0f);
                        uv1.values.push_back(part.hasUv1 ? 1.0f - float(part.uv1[i * 2 + 1]) : 0.0f);
                        uv1.values.push_back(0.0f);
                    }
                    if (anyColour) {
                        for (int j = 0; j < 4; ++j) colour.values.push_back(part.cw ? (j < part.cw ? float(part.colour[i * size_t(part.cw) + size_t(j)]) : 1.0f) : 1.0f);
                    }
                }
            }
        }
        if (mesh.polygonSizes.empty()) return -1;
        mesh.userNormals = true;
        mesh.uvs.push_back(std::move(uv0));
        if (anyUv1) mesh.uvs.push_back(std::move(uv1));
        if (anyColour) mesh.colours.push_back(std::move(colour));

        // morph targets: where each vertex goes at weight 1
        size_t targets = 0;
        for (const Part& part : parts) targets = (std::max)(targets, part.targets.size());
        if (targets) {
            std::vector<std::string> names;
            if (const Json* extras = g->Get("extras")) if (const Json* n = extras->Get("targetNames")) for (const Json& t : n->list) names.push_back(t.text);
            std::vector<double> weights;
            if (nodeWeights) weights = *nodeWeights;
            else if (const Json* w = g->Get("weights")) for (const Json& x : w->list) weights.push_back(x.number);
            for (size_t k = 0; k < targets; ++k) {
                Shape shape;
                shape.name = k < names.size() && !names[k].empty() ? WideOf(names[k]) : L"Target_" + std::to_wstring(k);
                shape.weight = k < weights.size() ? weights[k] : 0.0;
                std::set<int> done;
                for (const Part& part : parts) {
                    if (k >= part.targets.size() || part.targets[k].empty()) continue;
                    for (size_t i = 0; i < part.vertices.size(); ++i) {
                        const double* d = &part.targets[k][i * 3];
                        if (std::fabs(d[0]) + std::fabs(d[1]) + std::fabs(d[2]) < 1e-9) continue;
                        if (!done.insert(part.vertices[i]).second) continue;
                        const double file[3] = {d[0] * scale, d[1] * scale, d[2] * scale};
                        double own[3];
                        if (world) turn(file, own); else { own[0] = file[0]; own[1] = file[1]; own[2] = file[2]; }
                        shape.vertices.push_back(part.vertices[i]);
                        for (int j = 0; j < 3; ++j) shape.offsets.push_back(float(own[j]));
                    }
                }
                mesh.shapes.push_back(std::move(shape));
            }
        }

        // the skin: each joint's vertices and weights
        if (skin >= 0) {
            const Json* skins = root.Get("skins");
            const Json* s = skins ? skins->At(size_t(skin)) : nullptr;
            const Json* joints = s ? s->Get("joints") : nullptr;
            if (joints) {
                std::vector<Matrix> bindOf(joints->Size());
                if (s->Has("inverseBindMatrices")) {
                    std::vector<double> m;
                    int w = 0;
                    size_t n = 0;
                    if (Read(s->Int("inverseBindMatrices", -1), m, w, n) && w == 16 && n >= joints->Size()) {
                        for (size_t j = 0; j < joints->Size(); ++j) {
                            Matrix inv;
                            for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) inv.m[r][c] = m[j * 16 + size_t(c * 4 + r)];
                            for (int r = 0; r < 3; ++r) inv.m[r][3] *= scale;
                            bindOf[j] = Inverse(inv);   // the joint's world transform when the mesh was bound
                        }
                    } else Tell("the inverse bind matrices of a skin cannot be read");
                }
                std::vector<Bone> bones(joints->Size());
                for (size_t j = 0; j < bones.size(); ++j) bones[j].bind = bindOf[j];
                std::vector<char> assigned(mesh.positions.size() / 3, 0);
                for (const Part& part : parts) {
                    if (part.joints.empty()) continue;
                    for (size_t i = 0; i < part.vertices.size(); ++i) {
                        const int xv = part.vertices[i];
                        if (assigned[size_t(xv)]) continue;
                        assigned[size_t(xv)] = 1;
                        double total = 0;
                        std::vector<std::pair<size_t, double>> influences;
                        for (int set = 0; set < 2; ++set) {
                            const std::vector<double>& j = set ? part.joints1 : part.joints;
                            const std::vector<double>& w = set ? part.weights1 : part.weights;
                            if (j.empty()) continue;
                            for (int k = 0; k < 4; ++k) {
                                const double weight = w[i * 4 + size_t(k)];
                                const size_t joint = size_t(j[i * 4 + size_t(k)]);
                                if (weight > 1e-6 && joint < bones.size()) { influences.emplace_back(joint, weight); total += weight; }
                            }
                        }
                        if (total <= 0) continue;
                        for (const auto& in : influences) { bones[in.first].vertices.push_back(xv); bones[in.first].weights.push_back(float(in.second / total)); }
                    }
                }
                for (size_t j = 0; j < bones.size(); ++j) {
                    const int node = size_t(joints->list[j].number) < nodeOut.size() ? nodeOut[size_t(joints->list[j].number)] : -1;
                    if (node < 0 || bones[j].vertices.empty()) continue;
                    bones[j].node = node;
                    mesh.bones.push_back(std::move(bones[j]));
                }
                for (const Json& j : joints->list) {
                    const int node = size_t(j.number) < nodeOut.size() ? nodeOut[size_t(j.number)] : -1;
                    if (node >= 0) out.nodes[size_t(node)].joint = true;
                }
            }
        }
        const int at = int(out.meshes.size());
        out.meshes.push_back(std::move(mesh));
        return at;
    }

    // ---- nodes ----
    static Matrix FromQuaternion(const double q[4], const double t[3], const double s[3]) {
        double x = q[0], y = q[1], z = q[2], w = q[3];
        const double n = std::sqrt(x * x + y * y + z * z + w * w);
        if (n > 0) { x /= n; y /= n; z /= n; w /= n; } else { x = y = z = 0; w = 1; }
        Matrix m;
        m.m[0][0] = (1 - 2 * (y * y + z * z)) * s[0]; m.m[0][1] = (2 * (x * y - z * w)) * s[1];     m.m[0][2] = (2 * (x * z + y * w)) * s[2];     m.m[0][3] = t[0];
        m.m[1][0] = (2 * (x * y + z * w)) * s[0];     m.m[1][1] = (1 - 2 * (x * x + z * z)) * s[1]; m.m[1][2] = (2 * (y * z - x * w)) * s[2];     m.m[1][3] = t[1];
        m.m[2][0] = (2 * (x * z - y * w)) * s[0];     m.m[2][1] = (2 * (y * z + x * w)) * s[1];     m.m[2][2] = (1 - 2 * (x * x + y * y)) * s[2]; m.m[2][3] = t[2];
        return m;
    }

    std::vector<int> cameraOut, lightOut;

    int CameraOf(int index) {
        const Json* list = root.Get("cameras");
        const Json* g = list ? list->At(size_t(index)) : nullptr;
        if (!g) return -1;
        if (cameraOut.size() <= size_t(index)) cameraOut.resize(size_t(index) + 1, -2);
        if (cameraOut[size_t(index)] != -2) return cameraOut[size_t(index)];
        Camera c;
        if (g->Str("type") == "orthographic") {
            const Json* o = g->Get("orthographic");
            c.orthographic = true;
            if (o) { c.orthoHeight = o->Num("ymag", 1.0) * 2.0 * scale; c.nearPlane = o->Num("znear", 0.01) * scale; c.farPlane = o->Num("zfar", 1000.0) * scale; c.aspect = o->Num("ymag", 1.0) > 0 ? o->Num("xmag", 1.0) / o->Num("ymag", 1.0) : 1.0; }
        } else if (const Json* p = g->Get("perspective")) {
            const double yfov = p->Num("yfov", 0.8), aspect = p->Num("aspectRatio", 16.0 / 9.0);
            c.aspect = aspect;
            c.fieldOfView = 2.0 * std::atan(std::tan(yfov / 2.0) * aspect) * 180.0 / 3.14159265358979323846;   // across the width
            c.nearPlane = p->Num("znear", 0.01) * scale;
            if (p->Has("zfar")) c.farPlane = p->Num("zfar", 1000.0) * scale;
        }
        const int at = int(out.cameras.size());
        out.cameras.push_back(c);
        return cameraOut[size_t(index)] = at;
    }

    int LightOf(int index) {
        const Json* ext = root.Get("extensions");
        const Json* punctual = ext ? ext->Get("KHR_lights_punctual") : nullptr;
        const Json* list = punctual ? punctual->Get("lights") : nullptr;
        const Json* g = list ? list->At(size_t(index)) : nullptr;
        if (!g) return -1;
        if (lightOut.size() <= size_t(index)) lightOut.resize(size_t(index) + 1, -2);
        if (lightOut[size_t(index)] != -2) return lightOut[size_t(index)];
        Light l;
        const std::string type = g->Str("type");
        l.type = type == "directional" ? LightType::Directional : type == "spot" ? LightType::Spot : LightType::Point;
        if (const Json* c = g->Get("color")) for (int k = 0; k < 3 && size_t(k) < c->Size(); ++k) l.colour[k] = float(c->list[size_t(k)].number);
        // candela and lux to Softimage's intensity, as Sycles reads it (250 watts per unit for point and spot lights, watts per
        // square metre for infinite ones) with the usual 683 lumens per watt
        const double raw = g->Num("intensity", 1.0);
        l.intensity = l.type == LightType::Directional ? raw / 683.0 : raw * 4.0 * 3.14159265358979323846 / 683.0 / 250.0;
        if (l.type == LightType::Spot) if (const Json* s = g->Get("spot")) l.cone = 2.0 * s->Num("outerConeAngle", 0.7853981634) * 180.0 / 3.14159265358979323846;
        const int at = int(out.lights.size());
        out.lights.push_back(l);
        return lightOut[size_t(index)] = at;
    }

    std::vector<int> nodeOut;        // glTF node -> out.nodes (-1: not in the scene)
    std::vector<Matrix> worldOf;     // out.nodes -> world transform at rest, in Softimage units
    struct Pending { int node, mesh, skin; std::vector<double> weights; bool ownWeights; };
    std::vector<Pending> pending;    // skinned meshes, built once every joint has its node

    void AddNode(int index, int parent, std::vector<int>& visiting) {
        const Json* list = root.Get("nodes");
        const Json* g = list ? list->At(size_t(index)) : nullptr;
        if (!g || std::find(visiting.begin(), visiting.end(), index) != visiting.end() || visiting.size() > 256) return;
        Node n;
        n.parent = parent;
        n.name = WideOf(g->Str("name"));
        Matrix m;
        if (const Json* f = g->Get("matrix")) {
            if (f->Size() == 16) for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) m.m[r][c] = f->list[size_t(c * 4 + r)].number;
            for (int r = 0; r < 3; ++r) m.m[r][3] *= scale;
        } else {
            double t[3] = {0, 0, 0}, q[4] = {0, 0, 0, 1}, s[3] = {1, 1, 1};
            if (const Json* f = g->Get("translation")) for (int k = 0; k < 3 && size_t(k) < f->Size(); ++k) t[k] = f->list[size_t(k)].number * scale;
            if (const Json* f = g->Get("rotation")) for (int k = 0; k < 4 && size_t(k) < f->Size(); ++k) q[k] = f->list[size_t(k)].number;
            if (const Json* f = g->Get("scale")) for (int k = 0; k < 3 && size_t(k) < f->Size(); ++k) s[k] = f->list[size_t(k)].number;
            m = FromQuaternion(q, t, s);
        }
        Decompose(m, RotationOrder::XYZ, n.translation, n.rotation, n.scale);
        n.softimageScaling = false;   // glTF passes a parent's scale on as a matrix product
        const int mine = int(out.nodes.size());
        worldOf.resize(size_t(mine) + 1);
        worldOf[size_t(mine)] = parent >= 0 ? worldOf[size_t(parent)] * m : m;
        if (nodeOut.size() <= size_t(index)) nodeOut.resize(size_t(index) + 1, -1);
        nodeOut[size_t(index)] = mine;
        if (g->Has("mesh")) {
            const int gm = g->Int("mesh", -1);
            std::vector<double> weights;
            bool own = false;
            if (const Json* w = g->Get("weights")) { own = true; for (const Json& x : w->list) weights.push_back(x.number); }
            const Json* meshes = root.Get("meshes");
            const Json* mj = meshes ? meshes->At(size_t(gm)) : nullptr;
            if (mj && n.name.empty()) n.name = WideOf(mj->Str("name"));
            if (g->Has("skin")) pending.push_back({mine, gm, g->Int("skin", -1), weights, own});   // after all the nodes are there
            else if (mj && HasTargets(gm)) {
                std::vector<int> slots;
                const int mesh = BuildMesh(gm, -1, nullptr, own ? &weights : nullptr, slots);
                if (mesh >= 0) { n.mesh = mesh; n.materials = slots; }
            } else if (mj) {
                const int mesh = MeshOf(gm);
                if (mesh >= 0) { n.mesh = mesh; n.materials = meshMaterials[size_t(gm)]; }
            }
        }
        if (g->Has("camera")) n.camera = CameraOf(g->Int("camera", -1));
        if (const Json* ext = g->Get("extensions"))
            if (const Json* l = ext->Get("KHR_lights_punctual")) n.light = LightOf(l->Int("light", -1));
        if (n.name.empty()) n.name = (n.camera >= 0 ? L"Camera_" : n.light >= 0 ? L"Light_" : n.mesh >= 0 || g->Has("mesh") ? L"Mesh_" : L"Node_") + std::to_wstring(index);
        out.nodes.push_back(n);
        visiting.push_back(index);
        if (const Json* children = g->Get("children")) for (const Json& c : children->list) AddNode(int(c.number), mine, visiting);
        visiting.pop_back();
    }

    // ---- animation ----
    struct Sampler { std::vector<double> times, values; int width = 0; bool cubic = false, step = false; };

    bool LoadSampler(const Json& animation, int index, int width, Sampler& s) {
        const Json* samplers = animation.Get("samplers");
        const Json* g = samplers ? samplers->At(size_t(index)) : nullptr;
        if (!g) return false;
        int w = 0;
        size_t n = 0, m = 0;
        std::vector<double> in;
        if (!Read(g->Int("input", -1), s.times, w, n) || w != 1 || !Read(g->Int("output", -1), s.values, w, m) || n == 0) return false;
        const std::string kind = g->Str("interpolation");
        s.cubic = kind == "CUBICSPLINE";
        s.step = kind == "STEP";
        const size_t per = s.cubic ? 3u : 1u;
        if (width <= 0) width = int(s.values.size() / (n * per));   // morph weights: as many as the mesh has targets
        if (width <= 0 || s.values.size() < n * per * size_t(width)) return false;
        s.width = width;
        return true;
    }

    static void Eval(const Sampler& s, double t, double* result, bool rotation) {
        const size_t n = s.times.size(), w = size_t(s.width), per = s.cubic ? 3u : 1u;
        auto value = [&](size_t k, size_t part) { return &s.values[(k * per + (s.cubic ? part : 0)) * w]; };   // part: 0 in tangent, 1 value, 2 out tangent
        if (t <= s.times[0] || n == 1) { for (size_t i = 0; i < w; ++i) result[i] = value(0, 1)[i]; return; }
        if (t >= s.times[n - 1]) { for (size_t i = 0; i < w; ++i) result[i] = value(n - 1, 1)[i]; return; }
        const size_t k = size_t(std::upper_bound(s.times.begin(), s.times.end(), t) - s.times.begin()) - 1;
        const double t0 = s.times[k], t1 = s.times[k + 1], span = t1 - t0, u = span > 0 ? (t - t0) / span : 0.0;
        const double* a = value(k, 1);
        const double* b = value(k + 1, 1);
        if (s.step) { for (size_t i = 0; i < w; ++i) result[i] = a[i]; return; }
        if (s.cubic) {
            const double* m0 = value(k, 2);
            const double* m1 = value(k + 1, 0);
            const double u2 = u * u, u3 = u2 * u;
            const double h00 = 2 * u3 - 3 * u2 + 1, h10 = u3 - 2 * u2 + u, h01 = -2 * u3 + 3 * u2, h11 = u3 - u2;
            for (size_t i = 0; i < w; ++i) result[i] = h00 * a[i] + h10 * span * m0[i] + h01 * b[i] + h11 * span * m1[i];
        } else if (rotation && w == 4) {
            double dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
            double bb[4] = {b[0], b[1], b[2], b[3]};
            if (dot < 0) { for (double& c : bb) c = -c; dot = -dot; }
            double wa = 1.0 - u, wb = u;
            if (dot < 0.9995) { const double angle = std::acos(dot), sn = std::sin(angle); wa = std::sin((1.0 - u) * angle) / sn; wb = std::sin(u * angle) / sn; }
            for (int i = 0; i < 4; ++i) result[i] = wa * a[i] + wb * bb[i];
        } else {
            for (size_t i = 0; i < w; ++i) result[i] = a[i] + (b[i] - a[i]) * u;
        }
        if (rotation && w == 4) {
            const double l = std::sqrt(result[0] * result[0] + result[1] * result[1] + result[2] * result[2] + result[3] * result[3]);
            if (l > 0) for (int i = 0; i < 4; ++i) result[i] /= l;
        }
    }

    // The first animation, sampled at every frame (30 a second).
    void Animate(const ImportOptions& options) {
        const Json* animations = root.Get("animations");
        if (!animations || animations->Size() == 0) return;
        if (!options.animation) return;
        if (animations->Size() > 1) Tell("only the first of the file's " + std::to_string(animations->Size()) + " animations is imported");
        const Json& animation = animations->list[0];
        const Json* channels = animation.Get("channels");
        if (!channels) return;
        struct Channels { Sampler t, r, s, w; bool ht = false, hr = false, hs = false, hw = false; };
        std::map<int, Channels> perNode;
        double last = 0.0;
        for (const Json& c : channels->list) {
            const Json* target = c.Get("target");
            if (!target || !target->Has("node")) continue;
            const int node = target->Int("node", -1);
            if (node < 0 || size_t(node) >= nodeOut.size() || nodeOut[size_t(node)] < 0) continue;
            const std::string path = target->Str("path");
            Channels& ch = perNode[node];
            const int sampler = c.Int("sampler", -1);
            if (path == "translation") ch.ht = LoadSampler(animation, sampler, 3, ch.t);
            else if (path == "rotation") ch.hr = LoadSampler(animation, sampler, 4, ch.r);
            else if (path == "scale") ch.hs = LoadSampler(animation, sampler, 3, ch.s);
            else if (path == "weights") ch.hw = LoadSampler(animation, sampler, 0, ch.w);
            else { Tell("animation of " + path + " is not imported"); continue; }
            for (const Sampler* s : {&ch.t, &ch.r, &ch.s, &ch.w}) if (!s->times.empty()) last = (std::max)(last, s->times.back());
        }
        const double rate = 30.0;
        int frames = int(std::ceil(last * rate - 1e-9)) + 1;
        if (frames < 2) return;
        if (frames > 36000) { frames = 36000; Tell("the animation is longer than 20 minutes: the rest is left out"); }
        out.frameRate = rate;
        out.firstFrame = 1;
        out.lastFrame = frames;
        const Json* nodes = root.Get("nodes");
        for (auto& entry : perNode) {
            const Json* g = nodes ? nodes->At(size_t(entry.first)) : nullptr;
            Node& n = out.nodes[size_t(nodeOut[size_t(entry.first)])];
            Channels& ch = entry.second;
            if (g && (ch.ht || ch.hr || ch.hs)) {
                double t0[3] = {0, 0, 0}, q0[4] = {0, 0, 0, 1}, s0[3] = {1, 1, 1};
                if (const Json* f = g->Get("translation")) for (int k = 0; k < 3 && size_t(k) < f->Size(); ++k) t0[k] = f->list[size_t(k)].number;
                if (const Json* f = g->Get("rotation")) for (int k = 0; k < 4 && size_t(k) < f->Size(); ++k) q0[k] = f->list[size_t(k)].number;
                if (const Json* f = g->Get("scale")) for (int k = 0; k < 3 && size_t(k) < f->Size(); ++k) s0[k] = f->list[size_t(k)].number;
                n.track.clear();
                for (int f = 0; f < frames; ++f) {
                    const double time = f / rate;
                    double t[3] = {t0[0], t0[1], t0[2]}, q[4] = {q0[0], q0[1], q0[2], q0[3]}, s[3] = {s0[0], s0[1], s0[2]};
                    if (ch.ht) Eval(ch.t, time, t, false);
                    if (ch.hr) Eval(ch.r, time, q, true);
                    if (ch.hs) Eval(ch.s, time, s, false);
                    for (double& v : t) v *= scale;
                    const Matrix m = FromQuaternion(q, t, s);
                    double tr[3], ro[3], sc[3];
                    Decompose(m, n.rotationOrder, tr, ro, sc);
                    for (int k = 0; k < 3; ++k) n.track.push_back(tr[k]);
                    for (int k = 0; k < 3; ++k) n.track.push_back(ro[k]);
                    for (int k = 0; k < 3; ++k) n.track.push_back(sc[k]);
                }
                Unroll(n.track);
                if (!Varies(n.track, 9)) n.track.clear();
            }
            if (ch.hw && n.mesh >= 0) {
                Mesh& mesh = out.meshes[size_t(n.mesh)];
                std::vector<double> weights(size_t(ch.w.width));
                for (size_t k = 0; k < mesh.shapes.size() && k < size_t(ch.w.width); ++k) mesh.shapes[k].track.clear();
                for (int f = 0; f < frames; ++f) {
                    Eval(ch.w, f / rate, weights.data(), false);
                    for (size_t k = 0; k < mesh.shapes.size() && k < weights.size(); ++k) mesh.shapes[k].track.push_back(weights[k]);
                }
                for (Shape& shape : mesh.shapes) if (!Varies(shape.track, 1)) { if (!shape.track.empty()) shape.weight = shape.track[0]; shape.track.clear(); }
            }
        }
    }

    void Build(const ImportOptions& options) {
        out.centimetresPerUnit = options.centimetresPerUnit;
        scale = 100.0 / out.centimetresPerUnit;   // metres to Softimage units
        std::vector<int> roots;
        const Json* scenes = root.Get("scenes");
        const int chosen = root.Has("scene") ? root.Int("scene", 0) : 0;
        if (scenes && scenes->At(size_t(chosen))) {
            if (const Json* n = scenes->At(size_t(chosen))->Get("nodes")) for (const Json& r : n->list) roots.push_back(int(r.number));
            if (scenes->Size() > 1) Tell("the file has several scenes: only scene " + std::to_string(chosen) + " is imported");
        } else if (const Json* nodes = root.Get("nodes")) {   // no scene: nodes that are nobody's child
            std::set<int> children;
            for (const Json& n : nodes->list) if (const Json* c = n.Get("children")) for (const Json& i : c->list) children.insert(int(i.number));
            for (size_t i = 0; i < nodes->Size(); ++i) if (!children.count(int(i))) roots.push_back(int(i));
        }
        if (const Json* nodes = root.Get("nodes")) nodeOut.assign(nodes->Size(), -1);
        std::vector<int> visiting;
        for (int r : roots) AddNode(r, -1, visiting);
        for (const Pending& p : pending) {   // the skinned meshes
            std::vector<int> slots;
            const Matrix world = worldOf[size_t(p.node)];
            const int mesh = BuildMesh(p.mesh, p.skin, &world, p.ownWeights ? &p.weights : nullptr, slots);
            if (mesh >= 0) { out.nodes[size_t(p.node)].mesh = mesh; out.nodes[size_t(p.node)].materials = slots; }
        }
        Animate(options);
    }
};

}  // namespace

bool ImportGltf(const std::wstring& path, Scene& scene, const ImportOptions& options, std::vector<std::wstring>& notes, std::wstring& error) {
    try {
        Importer importer(path, scene, notes);
        if (!importer.Load(error)) return false;
        importer.Build(options);
        if (scene.nodes.empty()) { error = L"the file has no objects"; return false; }
        return true;
    } catch (const std::exception& e) {
        error = L"the file could not be read: " + WideOf(e.what());
        return false;
    }
}

}  // namespace xf
