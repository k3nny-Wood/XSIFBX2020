# XsiFbx 1.0: FBX 2020 and glTF for Softimage 2015

A separate add-on that brings current FBX and glTF 2.0 files into and out of Autodesk Softimage 2015 SP2 (64 bit, Windows).
Softimage's own FBX plug-in stays as it is.

## Install

Drag `XsiFbx-1.0.xsiaddon` into a Softimage 3D view (or File > Add-On > Install), choose the **User** location and restart.
Nothing else needs to be installed.

## Use

- **File > Import > XsiImport...** for `.fbx`, `.gltf` and `.glb`.
- **File > Export > XsiExport...** for the same three; the file's type picks the writer. It writes the selection, or the whole scene.

## What it does

- **FBX 2020** (binary or text), read and written with Autodesk's FBX SDK 2020.3.11.
- **glTF 2.0 / GLB** import and export, including skins, morph targets and animation.
- Meshes with UV sets, vertex colours, hard edges, creases and normals; hierarchy and transforms.
- Materials as Cycles Principled BSDF (needs Sycles), Softimage Phong, or the Vulkan PBR node of the XSI Vulkan Viewport add-on,
  with their pictures. glTF's clearcoat, sheen, anisotropy, IOR, specular and transmission values are carried.
- glTF export packs roughness, metallic and occlusion pictures into the single picture the format expects.
- Cameras, lights, animation, skeletons and envelopes, shape keys, model instances.
- A "One unit is (cm)" setting on import and export.
- Quixel Megascans files get the pictures lying beside them.

## Know before you use it

- Tested only with Softimage 2015 SP2 on Windows 11. Round trips are checked inside Softimage and against Blender;
  Maya, 3ds Max and Unreal have not been tried, and neither have large production character rigs.
- Chains arrive as nulls moved by keys: solvers, constraints, expressions and rig controls are not carried.
- Only a file's first animation is imported.
- glTF files with Draco or meshopt compression are not read. WebP and KTX2 pictures cannot be used.
- Undo may not remove everything an import made: delete the objects instead.
- Provided as is, without warranty. The full list of limits is in the README.

## Copyright notice

This software contains Autodesk® FBX® code developed by Autodesk, Inc. Copyright 2019 Autodesk, Inc. All rights, reserved. Such code is provided “as is” and Autodesk, Inc. disclaims any and all warranties, whether express or implied, including without limitation the implied warranties of merchantability, fitness for a particular purpose or non-infringement of third party rights. In no event shall Autodesk, Inc. be liable for any direct, indirect, incidental, special, exemplary, or consequential damages (including, but not limited to, procurement of substitute goods or services; loss of use, data, or profits; or business interruption) however caused and on any theory of liability, whether in contract, strict liability, or tort (including negligence or otherwise) arising in any way out of such code.
