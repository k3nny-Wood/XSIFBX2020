# XsiFbx

FBX import and export for Softimage 2015 SP2, built on Autodesk's current FBX SDK. It is a separate add-on: Softimage's
own FBX plug-in stays as it is.

## Build

Needs Softimage 2015 SP2 with its SDK, the **FBX SDK 2020.3.11** (installed separately; set `FBXSDK_ROOT` if it is
elsewhere) and Visual Studio 2022 with compiler **14.44** or newer, which the FBX SDK's libraries require.

    build.bat

The add-on is written to `workgroup\Addons\XsiFbx`. In Softimage, connect the `workgroup` folder in
**File > Plug-in Manager > Workgroups**.

## Use

- **File > Export > FBX 2020 (XsiFbx)...** writes the selected objects and their children; with nothing selected, every
  mesh, null and model under the scene root.
- **File > Import > FBX 2020 (XsiFbx)...** builds the file's objects under the scene root.
- Scripting: `Application.XsiFbxExport File, SelectionOnly, Ascii` and `Application.XsiFbxImport File`.

Files are written Y up, in centimetres, as binary FBX 2020 (or text). Import reads whatever the SDK reads and converts
other up axes and units: a Softimage unit counts as 10 cm.

## What is carried (stage 1)

- Hierarchy, names, translation, rotation with its order, scaling, and Softimage's way of passing a parent's scale on.
- Polygon meshes with any number of sides, UV sets, vertex colour sets, hard edges, edge creases (Softimage's 0 to 10 is
  the file's 0 to 1), normals. Imported normals become user normals; a mesh Softimage exported without user normals comes
  back without them.
- 3ds Max smoothing groups become hard edges.

## Limits

- Materials, textures, cameras, lights, skeletons, envelopes, shapes and animation are not carried yet (see
  `docs/PLAN.md`). Cameras, lights, bones and curves come through as plain nulls.
- Meshes are written as they are shown, deformations included, without geometry subdivision.
- A node with pivots, offsets or pre/post rotation is imported as the transform they add up to.
- Neutral poses are not handled: export writes the local values Softimage shows.
- Instances of one mesh become separate meshes. Vertex creases are not carried.
- Undo may not remove an imported mesh completely: delete the objects instead.
- In Softimage's script object model a polygon node's normal leaves user normals out.

## Tests

    python tools\xsitest.py test\roundtrip.vbs     scene -> file -> scene inside Softimage
    python tools\xsitest.py test\files.vbs         the commands, text files, file names, unreadable files
    python test\interop_blender.py                 Blender -> Softimage -> Blender (set BLENDER if not 5.2)

`Application.XsiFbxCopy(File)` copies the selection through a file and reports every difference.
