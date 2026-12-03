#include "xsi_materials.h"
#include <windows.h>
#include <xsi_application.h>
#include <xsi_cluster.h>
#include <xsi_color.h>
#include <xsi_geometry.h>
#include <xsi_imageclip2.h>
#include <xsi_material.h>
#include <xsi_parameter.h>
#include <xsi_primitive.h>
#include <xsi_shader.h>
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <sstream>

using namespace XSI;

namespace {

std::wstring Lower(std::wstring s) {
    for (wchar_t& c : s) c = wchar_t(towlower(c));
    return s;
}

// ---- reading ----

// The shader feeding a parameter (a connection comes from a shader's output).
Shader SourceShader(const Parameter& p) {
    if (!p.IsValid()) return Shader();
    const CRef source = p.GetSource();
    if (!source.IsValid()) return Shader();
    Shader shader(source);
    return shader.IsValid() ? shader : Shader(SIObject(source).GetParent());
}

Parameter Named(const CParameterRefArray& parameters, const wchar_t* name) {
    for (LONG i = 0; i < parameters.GetCount(); ++i) {
        const Parameter p(parameters[i]);
        if (p.GetScriptName() == name) return p;
    }
    return Parameter();
}

Parameter Input(const Shader& shader, const wchar_t* name) { return shader.IsValid() ? Named(shader.GetParameters(), name) : Parameter(); }

bool Is(const Shader& shader, const wchar_t* part) { return shader.IsValid() && Lower(shader.GetProgID().GetWideString()).find(part) != std::wstring::npos; }

// The picture file at the far end of a connection, through whatever nodes lie between.
std::wstring ClipFile(const CRef& source, int depth = 0) {
    if (!source.IsValid() || depth > 8) return std::wstring();
    ImageClip2 clip(source);
    if (clip.IsValid()) return clip.GetFileName().GetWideString();
    Shader shader(source);
    if (!shader.IsValid()) shader = Shader(SIObject(source).GetParent());
    if (!shader.IsValid()) return std::wstring();
    const CParameterRefArray& parameters = shader.GetParameters();
    for (LONG i = 0; i < parameters.GetCount(); ++i) {
        const std::wstring found = ClipFile(Parameter(parameters[i]).GetSource(), depth + 1);
        if (!found.empty()) return found;
    }
    return std::wstring();
}

std::wstring Picture(const Parameter& p) { return p.IsValid() ? ClipFile(p.GetSource()) : std::wstring(); }

float Number(const Shader& shader, const wchar_t* name, float otherwise) {
    const Parameter p = Input(shader, name);
    return p.IsValid() ? float(double(p.GetValue())) : otherwise;
}

bool Colour(const Shader& shader, const wchar_t* name, float into[3]) {
    const Parameter p = Input(shader, name);
    if (!p.IsValid()) return false;
    const CParameterRefArray& channels = p.GetParameters();
    const Parameter r = Named(channels, L"red"), g = Named(channels, L"green"), b = Named(channels, L"blue");
    if (!r.IsValid() || !g.IsValid() || !b.IsValid()) return false;
    into[0] = float(double(r.GetValue())); into[1] = float(double(g.GetValue())); into[2] = float(double(b.GetValue()));
    return true;
}

void ReadCycles(const Shader& surface, xf::Material& out) {
    out.linear = true;   // Cycles colours are linear
    Colour(surface, L"BaseColor", out.colour);
    out.metallic = Number(surface, L"Metallic", out.metallic);
    out.roughness = Number(surface, L"Roughness", out.roughness);
    out.specular = Number(surface, L"SpecularIORLevel", out.specular);
    out.opacity = Number(surface, L"Alpha", out.opacity);
    out.transmission = Number(surface, L"TransmissionWeight", out.transmission);
    out.ior = Number(surface, L"IOR", out.ior);
    out.coat = Number(surface, L"CoatWeight", 0.0f);
    out.coatRoughness = Number(surface, L"CoatRoughness", out.coatRoughness);
    out.sheen = Number(surface, L"SheenWeight", 0.0f);
    out.sheenRoughness = Number(surface, L"SheenRoughness", out.sheenRoughness);
    Colour(surface, L"SheenTint", out.sheenColour);
    out.anisotropy = Number(surface, L"Anisotropic", 0.0f);
    out.anisotropyRotation = Number(surface, L"AnisotropicRotation", 0.0f);
    float glow[3] = {0, 0, 0};
    if (Colour(surface, L"EmissionColor", glow)) {
        const float strength = Number(surface, L"EmissionStrength", 1.0f);
        for (int i = 0; i < 3; ++i) out.emission[i] = glow[i] * strength;
    }
    Shader base = SourceShader(Input(surface, L"BaseColor"));
    if (Is(base, L"mixcolor")) {   // the picture times a colour (glTF's factor) and/or times ambient occlusion
        for (int depth = 0; depth < 3 && Is(base, L"mixcolor"); ++depth) {
            const Shader other = SourceShader(Input(base, L"B"));
            if (other.IsValid()) {
                // a picture split by a Separate Color node: its red is the occlusion
                out.maps[xf::MapOcclusion] = Is(other, L"separatecolor") ? Picture(Input(other, L"Color")) : Picture(Input(base, L"B"));
            } else Colour(base, L"B", out.colour);
            const Shader below = SourceShader(Input(base, L"A"));
            if (Is(below, L"mixcolor")) { base = below; continue; }
            out.maps[xf::MapBaseColour] = Picture(Input(base, L"A"));
            break;
        }
    } else {
        out.maps[xf::MapBaseColour] = Picture(Input(surface, L"BaseColor"));
    }
    const Shader rough = SourceShader(Input(surface, L"Roughness"));
    const Shader metal = SourceShader(Input(surface, L"Metallic"));
    if (Is(rough, L"invert")) out.maps[xf::MapGlossiness] = Picture(Input(rough, L"Color"));
    else if (Is(rough, L"separatecolor")) out.maps[xf::MapPacked] = Picture(Input(rough, L"Color"));   // glTF's packed picture: green is the roughness
    else out.maps[xf::MapRoughness] = Picture(Input(surface, L"Roughness"));
    if (Is(metal, L"separatecolor")) { if (out.maps[xf::MapPacked].empty()) out.maps[xf::MapPacked] = Picture(Input(metal, L"Color")); }   // blue
    else out.maps[xf::MapMetallic] = Picture(Input(surface, L"Metallic"));
    out.maps[xf::MapSpecular] = Picture(Input(surface, L"SpecularIORLevel"));
    out.maps[xf::MapOpacity] = Picture(Input(surface, L"Alpha"));
    out.maps[xf::MapEmission] = Picture(Input(surface, L"EmissionColor"));
    out.maps[xf::MapTransmission] = Picture(Input(surface, L"TransmissionWeight"));
    Shader normal = SourceShader(Input(surface, L"Normal"));
    if (Is(normal, L"bump")) {
        out.maps[xf::MapBump] = Picture(Input(normal, L"Height"));
        normal = SourceShader(Input(normal, L"Normal"));
    }
    if (Is(normal, L"normalmap")) out.maps[xf::MapNormal] = Picture(Input(normal, L"Color"));
}

float ToLinear(float c) { c = (std::min)((std::max)(c, 0.0f), 1.0f); return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }

// The Vulkan PBR node of the XsiVulkanViewport add-on (glTF's inputs). Its colours are what a picker shows: made linear here.
void ReadVulkan(const Shader& surface, xf::Material& out) {
    out.linear = true;
    if (Colour(surface, L"albedo", out.colour)) for (float& c : out.colour) c = ToLinear(c);
    out.maps[xf::MapBaseColour] = Picture(Input(surface, L"albedo"));
    out.metallic = Number(surface, L"metallic", out.metallic);
    out.roughness = Number(surface, L"roughness", out.roughness);
    out.maps[xf::MapMetallic] = Picture(Input(surface, L"metallic"));
    out.maps[xf::MapRoughness] = Picture(Input(surface, L"roughness"));
    out.maps[xf::MapPacked] = Picture(Input(surface, L"orm_map"));
    out.maps[xf::MapNormal] = Picture(Input(surface, L"normal_map"));
    out.maps[xf::MapOcclusion] = Picture(Input(surface, L"ao_map"));
    float glow[3] = {0, 0, 0};
    if (Colour(surface, L"emissive", glow)) {
        const float strength = Number(surface, L"emissive_strength", 1.0f);
        for (int i = 0; i < 3; ++i) out.emission[i] = ToLinear(glow[i]) * strength;
    }
    out.maps[xf::MapEmission] = Picture(Input(surface, L"emissive"));
    out.ior = Number(surface, L"ior", 1.5f);
    out.specularFactor = Number(surface, L"specular", 1.0f);
    float tint[3] = {1, 1, 1};
    if (Colour(surface, L"specular_color", tint) && tint[0] + tint[1] + tint[2] > 0.0f) for (int i = 0; i < 3; ++i) out.specularColour[i] = tint[i];
    out.transmission = Number(surface, L"transmission", 0.0f);
    out.coat = Number(surface, L"coat", 0.0f);
    out.coatRoughness = Number(surface, L"coat_roughness", out.coatRoughness);
    out.sheen = Number(surface, L"sheen", 0.0f);
    out.sheenRoughness = Number(surface, L"sheen_roughness", out.sheenRoughness);
    {
        float sheenColour[3] = {0, 0, 0};
        if (Colour(surface, L"sheen_color", sheenColour)) for (int i = 0; i < 3; ++i) out.sheenColour[i] = ToLinear(sheenColour[i]);
    }
    out.anisotropy = Number(surface, L"anisotropy", 0.0f);
    out.anisotropyRotation = Number(surface, L"anisotropy_rotation", 0.0f);
    out.alphaMode = int(Number(surface, L"alpha_mode", 0.0f) + 0.5f);
    out.opacity = Number(surface, L"opacity", 1.0f);
    out.alphaCutoff = Number(surface, L"alpha_cutoff", 0.5f);
    out.normalScale = Number(surface, L"normal_scale", 1.0f);
    out.occlusionStrength = Number(surface, L"ao_strength", 1.0f);
}

// Softimage's own surfaces: colour, transparency and the pictures wired to them.
void ReadClassic(const Shader& surface, xf::Material& out) {
    if (!Colour(surface, L"diffuse", out.colour)) Colour(surface, L"color", out.colour);
    out.maps[xf::MapBaseColour] = Picture(Input(surface, L"diffuse"));
    if (out.maps[xf::MapBaseColour].empty()) out.maps[xf::MapBaseColour] = Picture(Input(surface, L"color"));
    const Parameter used = Input(surface, L"transparency_inuse");
    float transparency[3] = {0, 0, 0};
    if ((!used.IsValid() || bool(used.GetValue())) && Colour(surface, L"transparency", transparency))
        out.opacity = (std::max)(0.0f, 1.0f - (transparency[0] + transparency[1] + transparency[2]) / 3.0f);
    const float shine = Number(surface, L"shiny", 0.0f);
    if (shine > 0.0f) out.roughness = (std::max)(0.0f, 1.0f - std::sqrt((std::min)(shine, 100.0f) / 100.0f));
}

// ---- building ----

std::wstring Quoted(const std::wstring& text) {
    std::wstring out = L"\"";
    for (wchar_t c : text) {
        if (c == L'\r' || c == L'\n') continue;
        out += c;
        if (c == L'"') out += c;
    }
    return out + L"\"";
}

std::wstring Decimal(double v) {
    std::wostringstream o;
    o.imbue(std::locale::classic());
    o << v;
    return o.str();
}

// The material is made in the scene's library, so that no object is touched before it is complete.
const wchar_t* const kMake = LR"vbs(
Dim xfPath, xfCycles

Function XfNode(xfKind, xfName)
    Set XfNode = Application.CreateShaderFromProgID("CyclesShadersPlugin.Cycles" & xfKind & ".1.0", xfPath, xfName)
End Function

Sub XfWire(xfFrom, xfTo)
    Application.SIConnectShaderToCnxPoint xfFrom, xfTo, False
End Sub

Sub XfColour(xfPort, xfR, xfG, xfB)
    Application.SetValue xfPort & ".red", xfR
    Application.SetValue xfPort & ".green", xfG
    Application.SetValue xfPort & ".blue", xfB
End Sub

Function XfPicture(xfName, xfIsColour)
    Set xfImage = XfNode("ImageTexture", "img_" & xfName)
    Set xfClip = Application.SICreateImageClip2(xfMaps(xfName))
    XfWire xfClip(0).FullName, xfImage.FullName & ".image"
    If xfIsColour And LCase(Right(xfMaps(xfName), 4)) <> ".exr" Then
        Application.SetValue xfImage.FullName & ".ColorSpace", "color"
    Else
        Application.SetValue xfImage.FullName & ".ColorSpace", "none"
    End If
    Set XfPicture = xfImage
End Function

Sub XfBuildCycles(xfSurface, xfOld)
    XfWire xfSurface.FullName & ".outBSDF", xfPath & ".surface"
    Application.DisconnectAndDeleteOrUnnestShaders xfOld, xfPath
    xfPort = xfSurface.FullName & "."
    XfColour xfPort & "BaseColor", xfRed, xfGreen, xfBlue
    Application.SetValue xfPort & "Metallic", xfMetallic
    Application.SetValue xfPort & "Roughness", xfRoughness
    Application.SetValue xfPort & "SpecularIORLevel", xfSpecular
    Application.SetValue xfPort & "Alpha", xfOpacity
    Application.SetValue xfPort & "TransmissionWeight", xfTransmission
    Application.SetValue xfPort & "IOR", xfIor
    If xfCoat > 0 Then
        Application.SetValue xfPort & "CoatWeight", xfCoat
        Application.SetValue xfPort & "CoatRoughness", xfCoatRough
    End If
    If xfSheen > 0 Then
        Application.SetValue xfPort & "SheenWeight", xfSheen
        Application.SetValue xfPort & "SheenRoughness", xfSheenRough
        XfColour xfPort & "SheenTint", xfSheenRed, xfSheenGreen, xfSheenBlue
    End If
    If xfAniso > 0 Then
        Application.SetValue xfPort & "Anisotropic", xfAniso
        Application.SetValue xfPort & "AnisotropicRotation", xfAnisoRot
    End If
    XfColour xfPort & "EmissionColor", xfGlowRed, xfGlowGreen, xfGlowBlue
    Application.SetValue xfPort & "EmissionStrength", xfGlowStrength

    ' glTF's packed picture: occlusion in red, roughness in green, metallic in blue
    Set xfPacked = Nothing
    If xfMaps.Exists("Packed") Then
        Set xfPacked = XfNode("SeparateColor", "cycSeparatePacked")
        XfWire XfPicture("Packed", False).FullName & ".outColor", xfPacked.FullName & ".Color"
    End If
    If xfMaps.Exists("BaseColour") Then
        Set xfColourNode = XfPicture("BaseColour", True)
        xfColourPort = xfColourNode.FullName & ".outColor"
        If xfTinted Then   ' glTF's base colour factor times the picture
            Set xfTintNode = XfNode("MixColor", "cycMixTint")
            Application.SetValue xfTintNode.FullName & ".Type", "Multiply"
            Application.SetValue xfTintNode.FullName & ".Factor", 1
            XfWire xfColourPort, xfTintNode.FullName & ".A"
            XfColour xfTintNode.FullName & ".B", xfRed, xfGreen, xfBlue
            xfColourPort = xfTintNode.FullName & ".outResult"
        End If
        If xfMaps.Exists("Occlusion") Then
            Set xfMix = XfNode("MixColor", "cycMixColor")
            Application.SetValue xfMix.FullName & ".Type", "Multiply"
            Application.SetValue xfMix.FullName & ".Factor", 1
            XfWire xfColourPort, xfMix.FullName & ".A"
            If Not xfPacked Is Nothing And xfMaps("Occlusion") = xfMaps("Packed") Then
                XfWire xfPacked.FullName & ".outA", xfMix.FullName & ".B"   ' the red of the packed picture
            ElseIf xfLinear Then   ' (a glTF picture: the occlusion is its red)
                Set xfOccSplit = XfNode("SeparateColor", "cycSeparateOcclusion")
                XfWire XfPicture("Occlusion", False).FullName & ".outColor", xfOccSplit.FullName & ".Color"
                XfWire xfOccSplit.FullName & ".outA", xfMix.FullName & ".B"
            Else
                XfWire XfPicture("Occlusion", False).FullName & ".outColor", xfMix.FullName & ".B"
            End If
            XfWire xfMix.FullName & ".outResult", xfPort & "BaseColor"
        Else
            XfWire xfColourPort, xfPort & "BaseColor"
        End If
    End If
    If xfMaps.Exists("Metallic") Then
        XfWire XfPicture("Metallic", False).FullName & ".outColor", xfPort & "Metallic"
    ElseIf Not xfPacked Is Nothing Then
        XfWire xfPacked.FullName & ".outC", xfPort & "Metallic"   ' the blue
        Application.SetValue xfPort & "Metallic", 1
    End If
    If xfMaps.Exists("Roughness") Then
        XfWire XfPicture("Roughness", False).FullName & ".outColor", xfPort & "Roughness"
    ElseIf Not xfPacked Is Nothing Then
        XfWire xfPacked.FullName & ".outB", xfPort & "Roughness"   ' the green
    ElseIf xfMaps.Exists("Glossiness") Then
        Set xfInvert = XfNode("Invert", "cycInvert")
        XfWire XfPicture("Glossiness", False).FullName & ".outColor", xfInvert.FullName & ".Color"
        XfWire xfInvert.FullName & ".outColor", xfPort & "Roughness"
    End If
    If xfMaps.Exists("Specular") Then XfWire XfPicture("Specular", True).FullName & ".outColor", xfPort & "SpecularIORLevel"
    If xfMaps.Exists("Opacity") Then XfWire XfPicture("Opacity", False).FullName & ".outColor", xfPort & "Alpha"
    If xfMaps.Exists("Emission") Then
        XfWire XfPicture("Emission", True).FullName & ".outColor", xfPort & "EmissionColor"
    End If
    If xfMaps.Exists("Transmission") Then XfWire XfPicture("Transmission", False).FullName & ".outColor", xfPort & "TransmissionWeight"
    Set xfNormal = Nothing
    If xfMaps.Exists("Normal") Then
        Set xfNormal = XfNode("NormalMap", "cycNormalMap")
        XfWire XfPicture("Normal", False).FullName & ".outColor", xfNormal.FullName & ".Color"
    End If
    If xfMaps.Exists("Bump") Then
        Set xfBump = XfNode("Bump", "cycBump")
        Application.SetValue xfBump.FullName & ".Strength", 0.1
        XfWire XfPicture("Bump", False).FullName & ".outColor", xfBump.FullName & ".Height"
        If Not xfNormal Is Nothing Then XfWire xfNormal.FullName & ".outNormal", xfBump.FullName & ".Normal"
        XfWire xfBump.FullName & ".outNormal", xfPort & "Normal"
    ElseIf Not xfNormal Is Nothing Then
        XfWire xfNormal.FullName & ".outNormal", xfPort & "Normal"
    End If
    If xfMaps.Exists("Displacement") Then
        Set xfHeight = XfNode("Displacement", "cycDisplacement")
        Application.SetValue xfHeight.FullName & ".Midlevel", 0.5
        Application.SetValue xfHeight.FullName & ".Scale", 0.1   ' 1 cm of relief
        XfWire XfPicture("Displacement", False).FullName & ".outColor", xfHeight.FullName & ".Height"
        XfWire xfHeight.FullName & ".outDisplacement", xfPath & ".displacement"
    End If
End Sub

Sub XfBuildPhong(xfOld)
    xfPhong = xfOld & "."
    XfColour xfPhong & "diffuse", xfRed, xfGreen, xfBlue
    XfColour xfPhong & "ambient", xfRed, xfGreen, xfBlue
    If xfOpacity < 1 Then
        Application.SetValue xfPhong & "transparency_inuse", True
        XfColour xfPhong & "transparency", 1 - xfOpacity, 1 - xfOpacity, 1 - xfOpacity
    End If
    If xfMaps.Exists("BaseColour") Then
        Set xfImage = Application.CreateShaderFromProgID("Softimage.txt2d-image-explicit.1.0", xfPath, "img_BaseColour")
        Set xfClip = Application.SICreateImageClip2(xfMaps("BaseColour"))
        XfWire xfClip(0).FullName, xfImage.FullName & ".tex"
        XfWire xfImage.FullName, xfPhong & "diffuse"
        XfWire xfImage.FullName, xfPhong & "ambient"
    End If
    If xfMaps.Exists("Normal") Then   ' image clip -> Normal Map (XSINormalMap3) -> the Phong's bump port (the clip goes straight to the Map port)
        Set xfNormalClip = Application.SICreateImageClip2(xfMaps("Normal"))
        Set xfNormal = Application.CreateShaderFromProgID("Softimage.XSINormalMap3.1.0", xfPath, "NormalMap3")
        XfWire xfNormalClip(0).FullName, xfNormal.FullName & ".Map"
        XfWire xfNormal.FullName, xfPhong & "bump"
    End If
End Sub

)vbs"
LR"vbs(
Function XfScreen(xfLin)   ' linear light -> the colour a picker shows
    If xfLin <= 0.0031308 Then
        XfScreen = 12.92 * xfLin
    Else
        XfScreen = 1.055 * (xfLin ^ (1 / 2.4)) - 0.055
    End If
    If XfScreen > 1 Then XfScreen = 1
End Function

Function XfDisplay(xfValue)
    If xfLinear Then XfDisplay = XfScreen(xfValue) Else XfDisplay = xfValue
End Function

Sub XfVkPicture(xfKey, xfTo)
    Set xfImage = Application.CreateShaderFromProgID("Softimage.txt2d-image-explicit.1.0", xfPath, "img_" & xfKey)
    Set xfClip = Application.SICreateImageClip2(xfMaps(xfKey))
    XfWire xfClip(0).FullName, xfImage.FullName & ".tex"
    XfWire xfImage.FullName, xfTo
End Sub

' The Vulkan PBR node of the XsiVulkanViewport add-on (glTF's inputs). A picture on a colour or number input replaces its value.
Sub XfBuildVulkan(xfSurface, xfOld)
    XfWire xfSurface.FullName & ".out", xfPath & ".surface"
    Application.DisconnectAndDeleteOrUnnestShaders xfOld, xfPath
    xfPort = xfSurface.FullName & "."
    XfColour xfPort & "albedo", XfDisplay(xfRed), XfDisplay(xfGreen), XfDisplay(xfBlue)
    Application.SetValue xfPort & "metallic", xfMetallic
    Application.SetValue xfPort & "roughness", xfRoughness
    Application.SetValue xfPort & "ior", xfIor
    Application.SetValue xfPort & "specular", xfSpecFactor
    XfColour xfPort & "specular_color", xfSpecRed, xfSpecGreen, xfSpecBlue
    Application.SetValue xfPort & "transmission", xfTransmission
    Application.SetValue xfPort & "alpha_mode", xfAlphaMode
    Application.SetValue xfPort & "opacity", xfOpacity
    Application.SetValue xfPort & "alpha_cutoff", xfCutoff
    Application.SetValue xfPort & "normal_scale", xfNormalScale
    Application.SetValue xfPort & "ao_strength", xfOcclusion
    If xfCoat > 0 Then
        Application.SetValue xfPort & "coat", xfCoat
        Application.SetValue xfPort & "coat_roughness", xfCoatRough
    End If
    If xfSheen > 0 Then
        Application.SetValue xfPort & "sheen", xfSheen
        Application.SetValue xfPort & "sheen_roughness", xfSheenRough
        XfColour xfPort & "sheen_color", XfDisplay(xfSheenRed), XfDisplay(xfSheenGreen), XfDisplay(xfSheenBlue)
    End If
    If xfAniso > 0 Then
        Application.SetValue xfPort & "anisotropy", xfAniso
        Application.SetValue xfPort & "anisotropy_rotation", xfAnisoRot
    End If
    XfColour xfPort & "emissive", XfDisplay(xfGlowRed), XfDisplay(xfGlowGreen), XfDisplay(xfGlowBlue)
    Application.SetValue xfPort & "emissive_strength", xfGlowStrength
    If xfMaps.Exists("BaseColour") Then
        XfColour xfPort & "albedo_tint", XfDisplay(xfRed), XfDisplay(xfGreen), XfDisplay(xfBlue)   ' glTF's factor times the picture
        XfVkPicture "BaseColour", xfPort & "albedo"
    End If
    If xfMaps.Exists("Packed") Then XfVkPicture "Packed", xfPort & "orm_map"
    If xfMaps.Exists("Roughness") Then XfVkPicture "Roughness", xfPort & "roughness"
    If xfMaps.Exists("Metallic") Then XfVkPicture "Metallic", xfPort & "metallic"
    If xfMaps.Exists("Normal") Then XfVkPicture "Normal", xfPort & "normal_map"
    If xfMaps.Exists("Occlusion") Then XfVkPicture "Occlusion", xfPort & "ao_map"
    If xfMaps.Exists("Emission") And (xfGlowRed + xfGlowGreen + xfGlowBlue) > 0 Then XfVkPicture "Emission", xfPort & "emissive"
    If xfMaps.Exists("Packed") Then
        Application.SetValue xfPort & "roughness", 1
        Application.SetValue xfPort & "metallic", 1
    End If
End Sub

Function XfMake()
    Set xfMaterial = Application.ActiveProject.ActiveScene.ActiveMaterialLibrary.CreateMaterial("Phong", xfName)
    xfPath = xfMaterial.FullName
    xfOld = xfMaterial.Shaders(0).FullName   ' the new material's own Phong shader, named as the material
    Set xfSurface = Nothing
    If xfVulkan Then
        On Error Resume Next
        Set xfSurface = Application.CreateShaderFromProgID("XsiVulkanViewport.XsiVkPBR.1.0", xfPath, "vkpbr")
        Err.Clear
        On Error GoTo 0
        If Not xfSurface Is Nothing Then
            XfBuildVulkan xfSurface, xfOld
            XfMake = xfPath
            Exit Function
        End If
    End If
    If Not xfPhongOnly Then
        On Error Resume Next
        Set xfSurface = XfNode("PrincipledBSDF", "cycPrincipledBSDF")
        Err.Clear
        On Error GoTo 0
    End If
    If xfSurface Is Nothing Then
        XfBuildPhong xfOld
    Else
        XfBuildCycles xfSurface, xfOld
    End If
    XfMake = xfPath
End Function
)vbs";

}  // namespace

int MaterialReader::Add(const CRef& reference, xf::Scene& scene) {
    const Material material(reference);
    if (!material.IsValid() || material.GetName() == L"Scene_Material") return -1;
    const std::wstring key = material.GetFullName().GetWideString();
    const auto at = known_.find(key);
    if (at != known_.end()) return at->second;
    xf::Material out;
    out.name = material.GetName().GetWideString();
    const Shader surface = SourceShader(Named(material.GetParameters(), L"surface"));
    if (Is(surface, L"principledbsdf")) ReadCycles(surface, out);
    else if (Is(surface, L"xsivkpbr")) ReadVulkan(surface, out);
    else ReadClassic(surface, out);
    Shader relief = SourceShader(Named(material.GetParameters(), L"displacement"));
    if (!Is(relief, L"displacement")) {
        const CRefArray all = material.GetAllShaders();
        for (LONG i = 0; i < all.GetCount(); ++i) {
            const Shader shader(all[i]);
            if (Is(shader, L"cyclesdisplacement")) relief = shader;
        }
    }
    if (Is(relief, L"displacement")) out.maps[xf::MapDisplacement] = Picture(Input(relief, L"Height"));
    const int index = int(scene.materials.size());
    scene.materials.push_back(std::move(out));
    known_.emplace(key, index);
    return index;
}

std::wstring MaterialBuilder::Make(int index, std::vector<std::wstring>& notes) {
    if (index < 0 || size_t(index) >= scene_.materials.size()) return std::wstring();
    if (!made_[size_t(index)].empty()) return made_[size_t(index)];
    const xf::Material& m = scene_.materials[size_t(index)];
    std::wstring name;   // Softimage names: letters, numbers and underscores
    for (wchar_t c : m.name) name += iswalnum(c) && c < 128 ? c : L'_';
    if (name.empty() || iswdigit(name[0])) name = L"Material_" + name;
    const float glow = (std::max)((std::max)(m.emission[0], m.emission[1]), (std::max)(m.emission[2], 1.0f));
    std::wostringstream o;
    o << L"Dim xfMaps, xfName, xfRed, xfGreen, xfBlue, xfMetallic, xfRoughness, xfSpecular, xfOpacity, xfTransmission, xfIor, xfGlowRed, xfGlowGreen, xfGlowBlue, xfGlowStrength, xfPhongOnly, xfVulkan, xfLinear, xfAlphaMode, xfCutoff, xfNormalScale, xfOcclusion, xfSpecFactor, xfSpecRed, xfSpecGreen, xfSpecBlue, xfCoat, xfCoatRough, xfSheen, xfSheenRough, xfSheenRed, xfSheenGreen, xfSheenBlue, xfAniso, xfAnisoRot, xfTinted, xfColourPort\n";
    o << L"xfName = " << Quoted(name) << L"\n";
    o << L"xfPhongOnly = " << (phong_ ? L"True" : L"False") << L"\n";
    o << L"xfVulkan = " << (vulkan_ ? L"True" : L"False") << L"\n";
    o << L"xfLinear = " << (m.linear ? L"True" : L"False") << L"\n";
    o << L"xfAlphaMode = " << m.alphaMode << L"\nxfCutoff = " << Decimal(m.alphaCutoff) << L"\nxfNormalScale = " << Decimal(m.normalScale) << L"\nxfOcclusion = " << Decimal(m.occlusionStrength) << L"\n";
    o << L"xfSpecFactor = " << Decimal(m.specularFactor) << L"\nxfSpecRed = " << Decimal(m.specularColour[0]) << L"\nxfSpecGreen = " << Decimal(m.specularColour[1]) << L"\nxfSpecBlue = " << Decimal(m.specularColour[2]) << L"\n";
    o << L"xfTinted = " << (m.linear && !m.maps[xf::MapBaseColour].empty() && (m.colour[0] < 0.999f || m.colour[1] < 0.999f || m.colour[2] < 0.999f) ? L"True" : L"False") << L"\n";
    o << L"xfCoat = " << Decimal(m.coat) << L"\nxfCoatRough = " << Decimal(m.coatRoughness) << L"\nxfSheen = " << Decimal(m.sheen) << L"\nxfSheenRough = " << Decimal(m.sheenRoughness) << L"\n";
    o << L"xfSheenRed = " << Decimal(m.sheenColour[0]) << L"\nxfSheenGreen = " << Decimal(m.sheenColour[1]) << L"\nxfSheenBlue = " << Decimal(m.sheenColour[2]) << L"\nxfAniso = " << Decimal(m.anisotropy) << L"\nxfAnisoRot = " << Decimal(m.anisotropyRotation) << L"\n";
    const std::pair<const wchar_t*, double> values[] = {
        {L"xfRed", m.colour[0]}, {L"xfGreen", m.colour[1]}, {L"xfBlue", m.colour[2]}, {L"xfMetallic", m.metallic}, {L"xfRoughness", m.roughness},
        {L"xfSpecular", m.specular}, {L"xfOpacity", m.opacity}, {L"xfTransmission", m.transmission}, {L"xfIor", m.ior},
        {L"xfGlowRed", m.emission[0] / glow}, {L"xfGlowGreen", m.emission[1] / glow}, {L"xfGlowBlue", m.emission[2] / glow}, {L"xfGlowStrength", glow}};
    for (const auto& v : values) o << v.first << L" = " << Decimal(v.second) << L"\n";
    o << L"Set xfMaps = CreateObject(\"Scripting.Dictionary\")\n";
    for (int i = 0; i < xf::MapCount; ++i) {
        if (m.maps[i].empty()) continue;
        if (GetFileAttributesW(m.maps[i].c_str()) == INVALID_FILE_ATTRIBUTES) {
            notes.push_back(m.name + L": picture not found (" + std::wstring(xf::kMapNames[i], xf::kMapNames[i] + strlen(xf::kMapNames[i])) + L"): " + m.maps[i]);
            continue;
        }
        const std::string key = xf::kMapNames[i];
        o << L"xfMaps.Add " << Quoted(std::wstring(key.begin(), key.end())) << L", " << Quoted(m.maps[i]) << L"\n";
    }
    const std::wstring code = o.str() + kMake;
    CValueArray arguments;
    CValue result;
    if (Application().ExecuteScriptProcedure(CString(code.c_str()), L"VBScript", L"XfMake", arguments, result) != CStatus::OK) {
        notes.push_back(m.name + L": the material could not be made (see the error above)");
        return std::wstring();
    }
    made_[size_t(index)] = CString(result).GetWideString();
    return made_[size_t(index)];
}

void MaterialBuilder::Assign(X3DObject& object, const xf::Node& node, const xf::Mesh& mesh, std::vector<std::wstring>& notes) {
    auto assign = [&](const std::wstring& material, const CString& target) {
        CValueArray arguments;
        arguments.Add(CValue(CString(material.c_str()) + L"," + target));
        CValue unused;
        if (Application().ExecuteCommand(L"AssignMaterial", arguments, unused) != CStatus::OK) notes.push_back(node.name + L": a material could not be assigned");
    };
    for (size_t slot = 0; slot < node.materials.size(); ++slot) {
        if (slot > 0) {
            std::vector<LONG> polygons;
            for (size_t p = 0; p < mesh.polygonMaterials.size(); ++p) if (mesh.polygonMaterials[p] == int(slot)) polygons.push_back(LONG(p));
            if (polygons.empty()) continue;
            const std::wstring material = Make(node.materials[slot], notes);
            if (material.empty()) continue;
            CLongArray indices(LONG(polygons.size()));
            for (size_t i = 0; i < polygons.size(); ++i) indices[LONG(i)] = polygons[i];
            Geometry geometry = object.GetActivePrimitive().GetGeometry();
            Cluster cluster;
            const bool added = geometry.AddCluster(siPolygonCluster, scene_.materials[size_t(node.materials[slot])].name.c_str(), indices, cluster) == CStatus::OK;
            if (added) assign(material, cluster.GetFullName());
            else notes.push_back(node.name + L": a polygon cluster for a material could not be made");
        } else {
            const std::wstring material = Make(node.materials[slot], notes);
            if (!material.empty()) assign(material, object.GetFullName());
        }
    }
}
