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
std::wstring FileFrom(Context& context, bool save) {
    const CValueArray arguments = context.GetAttribute(L"Arguments");
    if (arguments.GetCount() > 0) {
        const CString given = arguments[0];
        if (given.Length() > 0) return given.GetWideString();
    }
    if (!Application().IsInteractive()) { Log(L"no file named", siErrorMsg); return std::wstring(); }
    wchar_t path[MAX_PATH] = {};
    OPENFILENAMEW dialog{sizeof dialog};
    dialog.hwndOwner = GetActiveWindow(); dialog.lpstrFile = path; dialog.nMaxFile = MAX_PATH;
    dialog.lpstrFilter = L"FBX (*.fbx)\0*.fbx\0All files\0*.*\0";
    dialog.lpstrDefExt = L"fbx";
    dialog.Flags = save ? OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR : OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    const BOOL chosen = save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog);
    return chosen ? std::wstring(path) : std::wstring();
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
std::vector<X3DObject> Build(const xf::Scene& scene, std::vector<std::wstring>& notes, bool phongMaterials = false) {
    std::vector<X3DObject> created, tops;
    BuildScene(scene, Application().GetActiveSceneRoot(), created, notes, phongMaterials);
    for (size_t i = 0; i < scene.nodes.size(); ++i) if (scene.nodes[i].parent < 0 && created[i].IsValid()) tops.push_back(created[i]);
    return tops;
}

// What the import options page last held (the menu import asks; a script names its own).
LONG g_materialType = 0;   // 0 Cycles Principled BSDF (Softimage Phong when the Sycles add-on is not there), 1 Softimage Phong, 2 no materials
bool g_findTextures = true, g_animation = true, g_instances = true;

}  // namespace

PLUGIN_EXPORT CStatus XSILoadPlugin(PluginRegistrar& reg) {
    reg.RegisterProperty(L"XsiFbxImportOptions");
    reg.PutAuthor(L"XsiFbx");
    reg.PutName(L"XsiFbx");
    reg.PutVersion(0, 1);
    reg.RegisterCommand(L"XsiFbxExport", L"XsiFbxExport");
    reg.RegisterCommand(L"XsiFbxImport", L"XsiFbxImport");
    reg.RegisterCommand(L"XsiFbxCopy", L"XsiFbxCopy");
    reg.RegisterMenu(siMenuMainFileExportID, L"XsiFbxExportMenu", true, false);
    reg.RegisterMenu(siMenuMainFileImportID, L"XsiFbxImportMenu", true, false);
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XSIUnloadPlugin(const PluginRegistrar&) { return CStatus::OK; }

// The import options page, opened by the menu's import.
PLUGIN_EXPORT CStatus XsiFbxImportOptions_Define(CRef& ref) {
    CustomProperty p = Context(ref).GetSource();
    Parameter q;
    p.AddParameter(L"materialtype", CValue::siInt4, siPersistable, L"Materials", L"", g_materialType, 0, 2, 0, 2, q);
    p.AddParameter(L"findtextures", CValue::siBool, siPersistable, L"Pictures Beside the File", L"", g_findTextures, q);
    p.AddParameter(L"animation", CValue::siBool, siPersistable, L"Animation", L"", g_animation, q);
    p.AddParameter(L"instances", CValue::siBool, siPersistable, L"Keep Instances", L"", g_instances, q);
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
    l.AddEnumControl(L"materialtype", kinds, L"Type", siControlCombo);
    l.AddItem(L"findtextures", L"Pictures Beside the File");
    l.EndGroup();
    l.AddGroup(L"Scene");
    l.AddItem(L"animation", L"Animation");
    l.AddItem(L"instances", L"Keep Instances");
    l.EndGroup();
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XsiFbxExportMenu_Init(CRef& ref) {
    Context context(ref);
    Menu menu = context.GetSource();
    MenuItem item;
    menu.AddCommandItem(L"FBX 2020 (XsiFbx)...", L"XsiFbxExport", item);
    return CStatus::OK;
}

PLUGIN_EXPORT CStatus XsiFbxImportMenu_Init(CRef& ref) {
    Context context(ref);
    Menu menu = context.GetSource();
    MenuItem item;
    menu.AddCommandItem(L"FBX 2020 (XsiFbx)...", L"XsiFbxImport", item);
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

    std::vector<X3DObject> roots = selectionOnly ? Selected() : std::vector<X3DObject>();
    if (roots.empty()) {   // nothing selected, or the whole scene asked for: everything but the camera and light rigs XSI makes
        const CRefArray children = Application().GetActiveSceneRoot().GetChildren();
        for (LONG i = 0; i < children.GetCount(); ++i) {
            const X3DObject child(children[i]);
            if (!child.IsValid()) continue;
            const CString type = child.GetType();
            if (type == L"polymsh" || type == L"null" || type == L"#model" || type == L"camera" || type == L"light" || type == L"CameraRoot") roots.push_back(child);
        }
    }
    if (roots.empty()) { Log(L"nothing to export", siWarningMsg); return CStatus::OK; }
    const std::wstring path = FileFrom(context, true);
    if (path.empty()) return CStatus::OK;

    std::vector<std::wstring> notes;
    xf::Scene scene;
    ReadScene(roots, scene, notes, arguments.GetCount() < 5 || bool(arguments[4]));
    std::wstring error;
    const bool ok = xf::ExportFbx(path, scene, options, notes, error);
    Warn(notes);
    if (!ok) Log(L"export failed: " + error, siErrorMsg);
    else Log(std::to_wstring(scene.nodes.size()) + L" object(s), " + std::to_wstring(scene.meshes.size()) + L" mesh(es) written to " + path);
    context.PutAttribute(L"ReturnValue", CValue(ok));
    return CStatus::OK;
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
    const bool askedForFile = arguments.GetCount() == 0 || CString(arguments[0]).Length() == 0;
    if (askedForFile && Application().IsInteractive()) {
        Application app;
        CustomProperty page;
        if (app.GetActiveSceneRoot().AddProperty(L"XsiFbxImportOptions", false, L"XsiFbxImportOptions", page) == CStatus::OK) {
            CValueArray ia; ia.Add(page.GetFullName()); ia.Add(CValue()); ia.Add(L"FBX Import"); ia.Add((LONG)siModal); ia.Add(true); CValue ir;
            const CStatus st = app.ExecuteCommand(L"InspectObj", ia, ir);
            if (st == CStatus::OK) {
                g_materialType = LONG(page.GetParameterValue(L"materialtype"));
                g_findTextures = bool(page.GetParameterValue(L"findtextures"));
                g_animation = bool(page.GetParameterValue(L"animation"));
                g_instances = bool(page.GetParameterValue(L"instances"));
            }
            CValueArray da; da.Add(page.GetFullName()); CValue dr; app.ExecuteCommand(L"DeleteObj", da, dr);
            if (st != CStatus::OK) return CStatus::OK;   // cancelled
            materialType = g_materialType;
            options.materials = materialType != 2;
            options.findTextures = g_findTextures;
            options.animation = g_animation;
            options.instances = g_instances;
        }
    }
    if (!xf::ImportFbx(path, scene, options, notes, error)) {
        Warn(notes);
        Log(L"import failed: " + error, siErrorMsg);
        return CStatus::OK;
    }
    Build(scene, notes, materialType == 1);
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
