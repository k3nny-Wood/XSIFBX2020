// Softimage add-on "XsiFbx": FBX import and export with Autodesk's current FBX SDK (docs/PLAN.md has the stages).
//   XsiFbxExport(File, SelectionOnly, Ascii)   writes the selected objects and their children, or the whole scene
//   XsiFbxImport(File, ..., Instances)         builds a file's objects under the scene root
//   XsiFbxCopy(File)                           development check: reads the selected objects, builds them again (through
//                                              the file when one is named) and reports every difference
#include <windows.h>
#include <commdlg.h>
#include <xsi_application.h>
#include <xsi_argument.h>
#include <xsi_command.h>
#include <xsi_context.h>
#include <xsi_customproperty.h>
#include <xsi_parameter.h>
#include <xsi_ppgitem.h>
#include <xsi_ppglayout.h>
#include <xsi_menu.h>
#include <xsi_menuitem.h>
#include <xsi_model.h>
#include <xsi_pluginregistrar.h>
#include <xsi_selection.h>
#include <xsi_status.h>
#include <string>
#include <vector>
#include "fbx_io.h"
#include "gltf_io.h"
#include "gltf_export.h"
#include "xsi_scene.h"

#define PLUGIN_EXPORT extern "C" __declspec(dllexport)

using namespace XSI;

namespace {

void Log(const std::wstring& text, siSeverityType severity = siInfoMsg) { Application().LogMessage(CString((L"[XsiFbx] " + text).c_str()), severity); }
void Warn(const std::vector<std::wstring>& notes) { for (const std::wstring& note : notes) Log(note, siWarningMsg); }

std::vector<X3DObject> Selected() {
    const Selection selection = Application().GetSelection();
    std::vector<X3DObject> objects;
    for (LONG i = 0; i < selection.GetCount(); ++i) {
        const X3DObject object(selection.GetItem(i));
        if (object.IsValid()) objects.push_back(object);
    }
    return objects;
}

// The file named in the command's argument, or else asked for; empty: cancelled.
std::wstring FileFrom(Context& context, bool save, const wchar_t* filter = L"FBX (*.fbx)\0*.fbx\0All files\0*.*\0", const wchar_t* extension = L"fbx", const wchar_t* extensions = nullptr) {
    const CValueArray arguments = context.GetAttribute(L"Arguments");
    if (arguments.GetCount() > 0) {
        const CString given = arguments[0];
        if (given.Length() > 0) return given.GetWideString();
    }
    if (!Application().IsInteractive()) { Log(L"no file named", siErrorMsg); return std::wstring(); }
    wchar_t path[MAX_PATH] = {};
    OPENFILENAMEW dialog{sizeof dialog};
    dialog.hwndOwner = GetActiveWindow(); dialog.lpstrFile = path; dialog.nMaxFile = MAX_PATH;
    dialog.lpstrFilter = filter;
    dialog.lpstrDefExt = extension;
    dialog.Flags = save ? OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR : OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    const BOOL chosen = save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog);
    if (!chosen) return std::wstring();
    std::wstring result(path);
    // a name typed without a type gets the one of the filter chosen (`extensions`: one per filter, separated by |)
    if (save && extensions && result.find(L'.', result.find_last_of(L"\\/") == std::wstring::npos ? 0 : result.find_last_of(L"\\/")) == std::wstring::npos) {
        std::wstring list(extensions), pick;
        size_t from = 0;
        for (DWORD i = 1; ; ++i) {
            const size_t bar = list.find(L'|', from);
            pick = list.substr(from, bar == std::wstring::npos ? std::wstring::npos : bar - from);
            if (i >= dialog.nFilterIndex || bar == std::wstring::npos) break;
            from = bar + 1;
        }
        if (!pick.empty()) result += L"." + pick;
    }
    return result;
}

// What an export takes: the selected objects, or with nothing selected (or the whole scene asked for) everything but the camera
// and light rigs XSI makes.
std::vector<X3DObject> ExportRoots(bool selectionOnly) {
    std::vector<X3DObject> roots = selectionOnly ? Selected() : std::vector<X3DObject>();
    if (roots.empty()) {
        const CRefArray children = Application().GetActiveSceneRoot().GetChildren();
        for (LONG i = 0; i < children.GetCount(); ++i) {
            const X3DObject child(children[i]);
            if (!child.IsValid()) continue;
            const CString type = child.GetType();
            if (type == L"polymsh" || type == L"null" || type == L"#model" || type == L"camera" || type == L"light" || type == L"CameraRoot") roots.push_back(child);
        }
    }
    return roots;
}

std::wstring ExtensionOf(const std::wstring& path) {
    const size_t dot = path.find_last_of(L'.'), cut = path.find_last_of(L"\\/");
    if (dot == std::wstring::npos || (cut != std::wstring::npos && dot < cut)) return std::wstring();
    std::wstring ext = path.substr(dot);
    for (wchar_t& c : ext) c = wchar_t(towlower(c));
    return ext;
}

CStatus Define(CRef& ref, const wchar_t* description) {
    Context context(ref);
    Command command = context.GetSource();
    command.PutDescription(description);
    command.EnableReturnValue(true);
    command.GetArguments().Add(L"File", L"");
    return CStatus::OK;
}

// Builds under the scene root and gives the top objects.
std::vector<X3DObject> Build(const xf::Scene& scene, std::vector<std::wstring>& notes, int materialType = 0) {
    std::vector<X3DObject> created, tops;
    BuildScene(scene, Application().GetActiveSceneRoot(), created, notes, materialType);
    for (size_t i = 0; i < scene.nodes.size(); ++i) if (scene.nodes[i].parent < 0 && created[i].IsValid()) tops.push_back(created[i]);
    return tops;
}

// What the import options page last held (the menu import asks; a script names its own).
LONG g_materialType = 0;   // 0 Cycles Principled BSDF (Softimage Phong when the Sycles add-on is not there), 1 Softimage Phong, 2 no materials, 3 Vulkan PBR
LONG g_gltfMaterialType = 3;   // the same for glTF files
bool g_findTextures = true, g_animation = true, g_instances = true;
double g_cmPerUnit = 10.0;   // what one Softimage unit is, in centimetres: the page lets the user say (Softimage itself does not store it)
bool g_askOptions = false;   // XsiImport chose the file itself: the import it passes it to still opens the options page

// Opens the import options page (modal); false: cancelled. The values it holds are left in the arguments and remembered.
// The export has one choice: how big a Softimage unit is. Cancelled: false.
bool AskExportUnit(const wchar_t* title) {
    Application app;
    CustomProperty page;
    if (app.GetActiveSceneRoot().AddProperty(L"XsiFbxExportOptions", false, L"XsiFbxExportOptions", page) != CStatus::OK) return true;
    CValueArray ia; ia.Add(page.GetFullName()); ia.Add(CValue()); ia.Add(title); ia.Add((LONG)siModal); ia.Add(true); CValue ir;
    const CStatus st = app.ExecuteCommand(L"InspectObj", ia, ir);
    if (st == CStatus::OK) g_cmPerUnit = double(page.GetParameterValue(L"unit"));
    CValueArray da; da.Add(page.GetFullName()); CValue dr; app.ExecuteCommand(L"DeleteObj", da, dr);
    return st == CStatus::OK;
}

bool AskOptions(const wchar_t* title, LONG& materialType, bool& findTextures, bool& animation, bool& instances) {
    Application app;
    g_materialType = materialType;
    CustomProperty page;
    if (app.GetActiveSceneRoot().AddProperty(L"XsiFbxImportOptions", false, L"XsiFbxImportOptions", page) != CStatus::OK) return true;   // no page: go on with what the command said
    CValueArray ia; ia.Add(page.GetFullName()); ia.Add(CValue()); ia.Add(title); ia.Add((LONG)siModal); ia.Add(true); CValue ir;
    const CStatus st = app.ExecuteCommand(L"InspectObj", ia, ir);
    if (st == CStatus::OK) {
        materialType = LONG(page.GetParameterValue(L"materialtype"));
        findTextures = bool(page.GetParameterValue(L"findtextures"));
        animation = bool(page.GetParameterValue(L"animation"));
        instances = bool(page.GetParameterValue(L"instances"));
        g_findTextures = findTextures; g_animation = animation; g_instances = instances;
        g_cmPerUnit = double(page.GetParameterValue(L"unit"));
    }
    CValueArray da; da.Add(page.GetFullName()); CValue dr; app.ExecuteCommand(L"DeleteObj", da, dr);
    return st == CStatus::OK;
}

}  // namespace

PLUGIN_EXPORT CStatus XSILoadPlugin(PluginRegistrar& reg) {
    reg.RegisterProperty(L"XsiFbxImportOptions");
    reg.RegisterProperty(L"XsiFbxExportOptions");
    reg.PutAuthor(L"XsiFbx");
    reg.PutName(L"XsiFbx");
    reg.PutVersion(0, 1);
    reg.RegisterCommand(L"XsiFbxExport", L"XsiFbxExport");
    reg.RegisterCommand(L"XsiExportGltf", L"XsiExportGltf");
    reg.RegisterCommand(L"XsiExport", L"XsiExport");
    reg.RegisterCommand(L"XsiFbxImport", L"XsiFbxImport");
    reg.RegisterCommand(L"XsiFbxImportGltf", L"XsiFbxImportGltf");
    reg.RegisterCommand(L"XsiImport", L"XsiImport");
    reg.RegisterCommand(L"XsiFbxCopy", L"XsiFbxCopy");
    reg.RegisterMenu(siMenuMainFileExportID, L"XsiFbxExportMenu", false, false);
    reg.RegisterMenu(siMenuMainFileImportID, L"XsiFbxImportMenu", false, false);
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XSIUnloadPlugin(const PluginRegistrar&) { return CStatus::OK; }

// The import options page, opened by the menu's import.
PLUGIN_EXPORT CStatus XsiFbxImportOptions_Define(CRef& ref) {
    CustomProperty p = Context(ref).GetSource();
    Parameter q;
    p.AddParameter(L"materialtype", CValue::siInt4, siPersistable, L"Materials", L"", g_materialType, 0, 3, 0, 3, q);
    p.AddParameter(L"findtextures", CValue::siBool, siPersistable, L"Pictures Beside the File", L"", g_findTextures, q);
    p.AddParameter(L"animation", CValue::siBool, siPersistable, L"Animation", L"", g_animation, q);
    p.AddParameter(L"instances", CValue::siBool, siPersistable, L"Keep Instances", L"", g_instances, q);
    p.AddParameter(L"unit", CValue::siDouble, siPersistable, L"Unit Size", L"", g_cmPerUnit, 0.001, 100000.0, 0.1, 1000.0, q);
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XsiFbxImportOptions_DefineLayout(CRef& ref) {
    PPGLayout l = Context(ref).GetSource();
    l.Clear();
    l.AddGroup(L"Materials");
    CValueArray kinds;
    kinds.Add(L"Cycles Principled BSDF"); kinds.Add((LONG)0);
    kinds.Add(L"Softimage Phong"); kinds.Add((LONG)1);
    kinds.Add(L"None"); kinds.Add((LONG)2);
    kinds.Add(L"Vulkan PBR (XsiVulkanViewport)"); kinds.Add((LONG)3);
    l.AddEnumControl(L"materialtype", kinds, L"Type", siControlCombo);
    l.AddItem(L"findtextures", L"Pictures Beside the File");
    l.EndGroup();
    l.AddGroup(L"Scene");
    l.AddItem(L"animation", L"Animation");
    l.AddItem(L"instances", L"Keep Instances");
    l.AddItem(L"unit", L"One unit is (cm)");   // 1 = centimetres, 10 = decimetres (Softimage's default), 100 = metres
    l.EndGroup();
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XsiFbxExportOptions_Define(CRef& ref) {
    CustomProperty p = Context(ref).GetSource();
    Parameter q;
    p.AddParameter(L"unit", CValue::siDouble, siPersistable, L"Unit Size", L"", g_cmPerUnit, 0.001, 100000.0, 0.1, 1000.0, q);
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XsiFbxExportOptions_DefineLayout(CRef& ref) {
    PPGLayout l = Context(ref).GetSource();
    l.Clear();
    l.AddItem(L"unit", L"One unit is (cm)");   // 1 = centimetres, 10 = decimetres (Softimage's default), 100 = metres
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XsiFbxExportMenu_Init(CRef& ref) {
    Context context(ref);
    Menu menu = context.GetSource();
    MenuItem item;
    menu.AddCommandItem(L"XsiExport...", L"XsiExport", item);   // glTF, GLB and FBX
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XsiFbxImportMenu_Init(CRef& ref) {
    Context context(ref);
    Menu menu = context.GetSource();
    MenuItem item;
    menu.AddCommandItem(L"XsiImport...", L"XsiImport", item);   // FBX, glTF and GLB
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XsiFbxExport_Init(CRef& ref) {
    Define(ref, L"Export objects to an FBX 2020 file");
    Context context(ref);
    Command command = context.GetSource();
    command.GetArguments().Add(L"SelectionOnly", true);
    command.GetArguments().Add(L"Ascii", false);
    command.GetArguments().Add(L"EmbedTextures", false);
    command.GetArguments().Add(L"Animation", true);
    return CStatus::OK;
}

// Returns true when the file was written.
PLUGIN_EXPORT CStatus XsiFbxExport_Execute(CRef& ref) {
    Context context(ref);
    context.PutAttribute(L"ReturnValue", CValue(false));
    const CValueArray arguments = context.GetAttribute(L"Arguments");
    const bool selectionOnly = arguments.GetCount() < 2 || bool(arguments[1]);
    xf::ExportOptions options;
    options.ascii = arguments.GetCount() > 2 && bool(arguments[2]);
    options.embedTextures = arguments.GetCount() > 3 && bool(arguments[3]);

    const std::vector<X3DObject> roots = ExportRoots(selectionOnly);
    if (roots.empty()) { Log(L"nothing to export", siWarningMsg); return CStatus::OK; }
    const std::wstring path = FileFrom(context, true);
    if (path.empty()) return CStatus::OK;

    std::vector<std::wstring> notes;
    xf::Scene scene;
    ReadScene(roots, scene, notes, arguments.GetCount() < 5 || bool(arguments[4]));
    scene.centimetresPerUnit = g_cmPerUnit;
    std::wstring error;
    const bool ok = xf::ExportFbx(path, scene, options, notes, error);
    Warn(notes);
    if (!ok) Log(L"export failed: " + error, siErrorMsg);
    else Log(std::to_wstring(scene.nodes.size()) + L" object(s), " + std::to_wstring(scene.meshes.size()) + L" mesh(es) written to " + path);
    context.PutAttribute(L"ReturnValue", CValue(ok));
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XsiExportGltf_Init(CRef& ref) {
    Define(ref, L"Export objects to a glTF 2.0 file (.glb, or .gltf with its .bin and pictures)");
    Context context(ref);
    Command command = context.GetSource();
    command.GetArguments().Add(L"SelectionOnly", true);
    command.GetArguments().Add(L"Animation", true);
    command.GetArguments().Add(L"CentimetresPerUnit", 0.0);   // 0: the size the last export or import page held (10 at first)
    return CStatus::OK;
}

// Returns true when the file was written.
PLUGIN_EXPORT CStatus XsiExportGltf_Execute(CRef& ref) {
    Context context(ref);
    context.PutAttribute(L"ReturnValue", CValue(false));
    const CValueArray arguments = context.GetAttribute(L"Arguments");
    const bool selectionOnly = arguments.GetCount() < 2 || bool(arguments[1]);
    const std::vector<X3DObject> roots = ExportRoots(selectionOnly);
    if (roots.empty()) { Log(L"nothing to export", siWarningMsg); return CStatus::OK; }
    std::wstring path = FileFrom(context, true, L"glTF binary (*.glb)\0*.glb\0glTF (*.gltf)\0*.gltf\0", L"glb", L"glb|gltf");
    if (path.empty()) return CStatus::OK;
    if (ExtensionOf(path).empty()) path += L".glb";
    xf::GltfExportOptions options;
    options.binary = ExtensionOf(path) != L".gltf";
    options.animation = arguments.GetCount() < 3 || bool(arguments[2]);
    std::vector<std::wstring> notes;
    xf::Scene scene;
    ReadScene(roots, scene, notes, options.animation);
    scene.centimetresPerUnit = arguments.GetCount() > 3 && double(arguments[3]) > 0 ? double(arguments[3]) : g_cmPerUnit;
    std::wstring error;
    const bool ok = xf::ExportGltf(path, scene, options, notes, error);
    Warn(notes);
    if (!ok) Log(L"glTF export failed: " + error, siErrorMsg);
    else Log(std::to_wstring(scene.nodes.size()) + L" object(s), " + std::to_wstring(scene.meshes.size()) + L" mesh(es) written to " + path);
    context.PutAttribute(L"ReturnValue", CValue(ok));
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XsiExport_Init(CRef& ref) {
    Define(ref, L"Export objects to a glTF, GLB or FBX file (the format follows the file's type)");
    Context context(ref);
    Command command = context.GetSource();
    command.GetArguments().Add(L"SelectionOnly", true);
    command.GetArguments().Add(L"Animation", true);
    return CStatus::OK;
}

// One Save dialog for every format; the type of the file chosen decides the writer. Returns true when the file was written.
PLUGIN_EXPORT CStatus XsiExport_Execute(CRef& ref) {
    Context context(ref);
    context.PutAttribute(L"ReturnValue", CValue(false));
    const CValueArray arguments = context.GetAttribute(L"Arguments");
    const bool selectionOnly = arguments.GetCount() < 2 || bool(arguments[1]);
    const bool animation = arguments.GetCount() < 3 || bool(arguments[2]);
    if (ExportRoots(selectionOnly).empty()) { Log(L"nothing to export", selectionOnly ? siWarningMsg : siWarningMsg); return CStatus::OK; }
    std::wstring path = FileFrom(context, true, L"glTF binary (*.glb)\0*.glb\0glTF (*.gltf)\0*.gltf\0FBX (*.fbx)\0*.fbx\0", L"glb", L"glb|gltf|fbx");
    if (path.empty()) return CStatus::OK;
    if (ExtensionOf(path).empty()) path += L".glb";
    const bool named = arguments.GetCount() > 0 && CString(arguments[0]).Length() > 0;   // a script that names its file is not asked
    if (!named && Application().IsInteractive() && !AskExportUnit(L"Export Units")) return CStatus::OK;   // cancelled
    const bool fbx = ExtensionOf(path) == L".fbx";
    CValueArray passed;
    passed.Add(CValue(CString(path.c_str())));
    passed.Add(CValue(selectionOnly));
    if (fbx) { passed.Add(CValue(false)); passed.Add(CValue(false)); }   // binary, pictures by path
    passed.Add(CValue(animation));
    CValue result;
    const CStatus status = Application().ExecuteCommand(fbx ? L"XsiFbxExport" : L"XsiExportGltf", passed, result);
    context.PutAttribute(L"ReturnValue", result);
    return status;
}

PLUGIN_EXPORT CStatus XsiFbxImport_Init(CRef& ref) {
    Define(ref, L"Import an FBX file");
    Context context(ref);
    Command command = context.GetSource();
    command.GetArguments().Add(L"Materials", true);
    command.GetArguments().Add(L"FindTextures", true);
    command.GetArguments().Add(L"Animation", true);
    command.GetArguments().Add(L"Instances", true);
    command.GetArguments().Add(L"MaterialType", (LONG)0);   // 0 Cycles Principled BSDF (Phong without the Sycles add-on), 1 Softimage Phong
    return CStatus::OK;
}

// Returns the number of objects made; -1: the file could not be read.
PLUGIN_EXPORT CStatus XsiFbxImport_Execute(CRef& ref) {
    Context context(ref);
    context.PutAttribute(L"ReturnValue", CValue(LONG(-1)));
    const std::wstring path = FileFrom(context, false);
    if (path.empty()) return CStatus::OK;
    std::vector<std::wstring> notes;
    xf::Scene scene;
    std::wstring error;
    const CValueArray arguments = context.GetAttribute(L"Arguments");
    xf::ImportOptions options;
    options.materials = arguments.GetCount() < 2 || bool(arguments[1]);
    options.findTextures = arguments.GetCount() < 3 || bool(arguments[2]);
    options.animation = arguments.GetCount() < 4 || bool(arguments[3]);
    options.instances = arguments.GetCount() < 5 || bool(arguments[4]);
    LONG materialType = arguments.GetCount() > 5 ? LONG(arguments[5]) : 0;
    // asked for the file by the menu: the options page opens too (Cancel stops the import)
    const bool askedForFile = arguments.GetCount() == 0 || CString(arguments[0]).Length() == 0 || g_askOptions;
    g_askOptions = false;
    if (askedForFile && Application().IsInteractive()) {
        bool findTextures = g_findTextures, animation = g_animation, instances = g_instances;
        materialType = g_materialType;
        if (!AskOptions(L"FBX Import", materialType, findTextures, animation, instances)) return CStatus::OK;   // cancelled
        g_materialType = materialType;
        options.materials = materialType != 2;
        options.findTextures = findTextures;
        options.animation = animation;
        options.instances = instances;
    }
    options.centimetresPerUnit = g_cmPerUnit;
    if (!xf::ImportFbx(path, scene, options, notes, error)) {
        Warn(notes);
        Log(L"import failed: " + error, siErrorMsg);
        return CStatus::OK;
    }
    Build(scene, notes, int(materialType));
    Warn(notes);
    Log(std::to_wstring(scene.nodes.size()) + L" object(s), " + std::to_wstring(scene.meshes.size()) + L" mesh(es) imported from " + path);
    context.PutAttribute(L"ReturnValue", CValue(LONG(scene.nodes.size())));
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XsiImport_Init(CRef& ref) {
    Define(ref, L"Import an FBX, glTF or GLB file (the format follows the file's type)");
    return CStatus::OK;
}

// Asks for the file (one dialog for every format), then hands it to the FBX or the glTF import. Returns the number of objects made.
PLUGIN_EXPORT CStatus XsiImport_Execute(CRef& ref) {
    Context context(ref);
    context.PutAttribute(L"ReturnValue", CValue(LONG(-1)));
    const CValueArray arguments = context.GetAttribute(L"Arguments");
    const bool named = arguments.GetCount() > 0 && CString(arguments[0]).Length() > 0;
    const std::wstring path = FileFrom(context, false, L"FBX, glTF and GLB\0*.fbx;*.gltf;*.glb\0FBX (*.fbx)\0*.fbx\0glTF / GLB (*.gltf;*.glb)\0*.gltf;*.glb\0All files\0*.*\0", L"fbx");
    if (path.empty()) return CStatus::OK;
    std::wstring ext = path.size() > 4 ? path.substr(path.find_last_of(L'.') == std::wstring::npos ? path.size() : path.find_last_of(L'.')) : std::wstring();
    for (wchar_t& c : ext) c = towlower(c);
    const bool gltf = ext == L".gltf" || ext == L".glb";
    g_askOptions = !named;   // a file chosen here gets the options page; one a script named does not
    CValueArray passed;
    passed.Add(CValue(CString(path.c_str())));
    CValue result;
    const CStatus status = Application().ExecuteCommand(gltf ? L"XsiFbxImportGltf" : L"XsiFbxImport", passed, result);
    g_askOptions = false;
    context.PutAttribute(L"ReturnValue", result);
    return status;
}

PLUGIN_EXPORT CStatus XsiFbxImportGltf_Init(CRef& ref) {
    Define(ref, L"Import a glTF 2.0 file (.gltf or .glb)");
    Context context(ref);
    Command command = context.GetSource();
    command.GetArguments().Add(L"MaterialType", (LONG)3);   // 0 Cycles Principled BSDF, 1 Softimage Phong, 2 none, 3 Vulkan PBR (the Cycles kind without the XsiVulkanViewport add-on)
    command.GetArguments().Add(L"CentimetresPerUnit", 0.0);   // 0: the size the last page held (10 at first)
    return CStatus::OK;
}

// Returns the number of objects made; -1: the file could not be read.
PLUGIN_EXPORT CStatus XsiFbxImportGltf_Execute(CRef& ref) {
    Context context(ref);
    context.PutAttribute(L"ReturnValue", CValue(LONG(-1)));
    const std::wstring path = FileFrom(context, false, L"glTF (*.gltf;*.glb)\0*.gltf;*.glb\0All files\0*.*\0", L"glb");
    if (path.empty()) return CStatus::OK;
    const CValueArray arguments = context.GetAttribute(L"Arguments");
    LONG materialType = arguments.GetCount() > 1 ? LONG(arguments[1]) : g_gltfMaterialType;
    const bool askedForFile = arguments.GetCount() == 0 || CString(arguments[0]).Length() == 0 || g_askOptions;
    g_askOptions = false;
    xf::ImportOptions options;
    if (askedForFile && Application().IsInteractive()) {
        bool findTextures = false, animation = true, instances = true;
        materialType = g_gltfMaterialType;
        if (!AskOptions(L"glTF Import", materialType, findTextures, animation, instances)) return CStatus::OK;
        g_gltfMaterialType = materialType;
        options.instances = instances;
        options.animation = animation;
    }
    std::vector<std::wstring> notes;
    xf::Scene scene;
    std::wstring error;
    options.centimetresPerUnit = arguments.GetCount() > 2 && double(arguments[2]) > 0 ? double(arguments[2]) : g_cmPerUnit;
    if (!xf::ImportGltf(path, scene, options, notes, error)) {
        Warn(notes);
        Log(L"glTF import failed: " + error, siErrorMsg);
        return CStatus::OK;
    }
    if (materialType == 2) scene.materials.clear();
    for (xf::Node& n : scene.nodes) if (materialType == 2) n.materials.clear();
    Build(scene, notes, int(materialType));
    Warn(notes);
    Log(std::to_wstring(scene.nodes.size()) + L" object(s), " + std::to_wstring(scene.meshes.size()) + L" mesh(es) imported from " + path);
    context.PutAttribute(L"ReturnValue", CValue(LONG(scene.nodes.size())));
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XsiFbxCopy_Init(CRef& ref) { return Define(ref, L"Copy the selected objects through the FBX exchange form and report differences"); }

// Returns the number of differences; -1: nothing was selected, or the file step failed.
PLUGIN_EXPORT CStatus XsiFbxCopy_Execute(CRef& ref) {
    Context context(ref);
    context.PutAttribute(L"ReturnValue", CValue(LONG(-1)));
    const std::vector<X3DObject> roots = Selected();
    if (roots.empty()) { Log(L"select the objects to copy", siWarningMsg); return CStatus::OK; }
    const CValueArray arguments = context.GetAttribute(L"Arguments");
    const CString file = arguments.GetCount() > 0 ? CString(arguments[0]) : CString();

    std::vector<std::wstring> notes;
    xf::Scene read, built;
    ReadScene(roots, read, notes);
    if (file.Length() > 0) {
        std::wstring error;
        xf::ImportOptions asWritten;
        asWritten.findTextures = false;
        if (!xf::ExportFbx(file.GetWideString(), read, xf::ExportOptions(), notes, error) || !xf::ImportFbx(file.GetWideString(), built, asWritten, notes, error)) {
            Warn(notes);
            Log(L"the file step failed: " + error, siErrorMsg);
            return CStatus::OK;
        }
    } else {
        built = read;
    }
    const std::vector<X3DObject> copies = Build(built, notes);
    std::vector<std::wstring> unused;
    xf::Scene again;
    ReadScene(copies, again, unused);
    for (size_t i = 0; i < again.nodes.size() && i < read.nodes.size(); ++i) again.nodes[i].name = read.nodes[i].name;   // renamed to avoid clashes
    const std::vector<std::wstring> differences = xf::Differences(read, again);

    Warn(notes);
    for (const std::wstring& line : differences) Log(L"differs: " + line, siWarningMsg);
    Log(std::to_wstring(read.nodes.size()) + L" node(s), " + std::to_wstring(read.meshes.size()) + L" mesh(es) copied, " + std::to_wstring(differences.size()) + L" difference(s)");
    context.PutAttribute(L"ReturnValue", CValue(LONG(differences.size())));
    return CStatus::OK;
}
