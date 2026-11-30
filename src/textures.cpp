#include "textures.h"
#include <windows.h>
#include <algorithm>
#include <cwctype>

namespace xf {
namespace {

std::wstring Lower(std::wstring s) {
    for (wchar_t& c : s) c = wchar_t(towlower(c));
    return s;
}

std::vector<std::wstring> Words(const std::wstring& s) {
    std::vector<std::wstring> words(1);
    for (wchar_t c : s) {
        if (c == L'_' || c == L'-' || c == L'.' || c == L' ') { if (!words.back().empty()) words.emplace_back(); }
        else words.back() += c;
    }
    if (words.back().empty()) words.pop_back();
    return words;
}

int MapOf(const std::wstring& word) {
    static const struct { const wchar_t* word; Map map; } kWords[] = {
        {L"albedo", MapBaseColour}, {L"basecolor", MapBaseColour}, {L"basecolour", MapBaseColour}, {L"diffuse", MapBaseColour}, {L"color", MapBaseColour},
        {L"metalness", MapMetallic}, {L"metallic", MapMetallic}, {L"roughness", MapRoughness}, {L"gloss", MapGlossiness}, {L"glossiness", MapGlossiness},
        {L"specular", MapSpecular}, {L"normal", MapNormal}, {L"nrm", MapNormal}, {L"bump", MapBump}, {L"displacement", MapDisplacement}, {L"height", MapDisplacement},
        {L"opacity", MapOpacity}, {L"alpha", MapOpacity}, {L"emissive", MapEmission}, {L"emission", MapEmission}, {L"ao", MapOcclusion}, {L"ambientocclusion", MapOcclusion},
        {L"translucency", MapTransmission}, {L"transmission", MapTransmission}};
    for (const auto& w : kWords) if (word == w.word) return w.map;
    return -1;
}

// "lod3" -> 3; -1: not a level.
int LevelOf(const std::wstring& word) { return word.size() == 4 && word.compare(0, 3, L"lod") == 0 && iswdigit(word[3]) ? word[3] - L'0' : -1; }

int SizeOf(const std::wstring& word) { return word.size() == 2 && word[1] == L'k' && iswdigit(word[0]) ? word[0] - L'0' : 0; }

struct Found { std::wstring path; int score = -1000; };

void Search(const std::wstring& folder, const std::wstring& asset, const std::wstring& id, int level, Found found[MapCount]) {
    WIN32_FIND_DATAW data;
    const HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const std::wstring name = Lower(data.cFileName);
        const size_t dot = name.find_last_of(L'.');
        if (dot == std::wstring::npos) continue;
        const std::wstring type = name.substr(dot + 1), stem = name.substr(0, dot);
        if (type != L"jpg" && type != L"jpeg" && type != L"png" && type != L"tif" && type != L"tiff" && type != L"exr" && type != L"tga") continue;
        const std::vector<std::wstring> words = Words(stem);
        const bool ours = stem.compare(0, asset.size(), asset) == 0 || (id.size() >= 5 && std::find(words.begin(), words.end(), id) != words.end());
        if (!ours) continue;
        // the map is named by the last word that names one; what follows it can only be a level
        int map = -1, mine = -1, size = 0;
        for (const std::wstring& w : words) {
            if (MapOf(w) >= 0) map = MapOf(w);
            if (LevelOf(w) >= 0) mine = LevelOf(w);
            if (SizeOf(w)) size = SizeOf(w);
        }
        if (map < 0) continue;
        int score = size * 10;
        if (mine >= 0 && mine == level) score += 5;          // made for this level of detail
        else if (mine < 0) score += map == MapNormal ? 1 : 3;
        else if (map == MapNormal && mine == 0) score += 2;
        else score -= 5;
        if ((type == L"exr") == (map == MapDisplacement)) score += 1;   // heights keep their range in an EXR
        if (score > found[map].score) found[map] = {folder + L"\\" + data.cFileName, score};
    } while (FindNextFileW(find, &data));
    FindClose(find);
}

}  // namespace

void AddTexturesBeside(const std::wstring& file, Scene& scene, std::vector<std::wstring>& notes) {
    bool wanted = scene.materials.empty();
    for (const Material& m : scene.materials) wanted = wanted || !m.HasMaps();
    if (!wanted || scene.meshes.empty()) return;

    const size_t cut = file.find_last_of(L"\\/");
    if (cut == std::wstring::npos) return;
    const std::wstring folder = file.substr(0, cut);
    std::wstring stem = file.substr(cut + 1);
    stem = Lower(stem.substr(0, stem.find_last_of(L'.')));
    int level = -1;
    const size_t last = stem.find_last_of(L'_');
    if (last != std::wstring::npos && LevelOf(stem.substr(last + 1)) >= 0) { level = LevelOf(stem.substr(last + 1)); stem.resize(last); }
    const std::vector<std::wstring> words = Words(stem);
    if (words.empty()) return;

    Found found[MapCount];
    Search(folder, stem, words.back(), level, found);
    const std::wstring here = Lower(folder.substr(folder.find_last_of(L"\\/") + 1));
    if (here.compare(0, 3, L"var") == 0) {   // a variant's folder: the pictures lie one up
        const size_t up = folder.find_last_of(L"\\/");
        if (up != std::wstring::npos) Search(folder.substr(0, up), stem, words.back(), level, found);
    }
    Search(folder + L"\\textures", stem, words.back(), level, found);
    int count = 0;
    for (const Found& f : found) count += !f.path.empty();
    if (!count) return;

    if (scene.materials.empty()) {
        Material material;
        material.name.assign(stem.begin(), stem.end());
        scene.materials.push_back(material);
        for (Node& n : scene.nodes) if (n.mesh >= 0 && n.materials.empty()) n.materials = {0};
    }
    for (Material& m : scene.materials) {
        if (m.HasMaps()) continue;
        for (int i = 0; i < MapCount; ++i) m.maps[i] = found[i].path;
        // the numbers beside a picture are not used; the others get what fits a scanned surface
        m.colour[0] = m.colour[1] = m.colour[2] = 0.8f;
        m.opacity = 1.0f;
        m.metallic = 0.0f;
        if (m.maps[MapRoughness].empty()) m.roughness = 0.6f;
    }
    notes.push_back(std::to_wstring(count) + L" picture(s) found beside the file were put on its materials");
}

}  // namespace xf
