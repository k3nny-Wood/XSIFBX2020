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
  mesh, null, model, camera and light under the scene root.
- **File > Import > FBX 2020 (XsiFbx)...** asks for the file, then for the import options (the **Materials** type: Cycles Principled BSDF, Softimage Phong or none; pictures beside the file; animation; keep instances), and builds the file's objects under the scene root. Cancel stops the import. From a script, `MaterialType` 0 is Cycles Principled BSDF and 1 is Softimage Phong; the options page only opens when the command has to ask for the file itself.
- Scripting:
  - `Application.XsiFbxExport File, SelectionOnly, Ascii, EmbedTextures, Animation`
  - `Application.XsiFbxImport File, Materials, FindTextures, Animation, Instances, MaterialType`

Files are written Y up, in centimetres, as binary FBX 2020 (or text). Import reads whatever the SDK reads and converts
other up axes and units: a Softimage unit counts as 10 cm.

## What is carried

**Objects and meshes**
- Hierarchy, names, translation, rotation with its order, scaling, and Softimage's way of passing a parent's scale on.
- Polygon meshes with any number of sides, UV sets, vertex colour sets (kept in floating point), hard edges, edge
  creases (Softimage's 0 to 10 is the file's 0 to 1), normals. Imported normals become user normals; a mesh Softimage
  exported without user normals comes back without them. 3ds Max smoothing groups become hard edges.

**Materials and textures**
- Import makes a Cycles **Principled BSDF** per material when the Sycles add-on is installed (and the Materials type is Cycles), otherwise, or when Softimage Phong is chosen, a plain Softimage Phong with
  colour, transparency, the colour picture and a normal map (picture -> Normal Map shader -> the Phong's bump port); the other pictures need the Cycles type. Several materials on one mesh go on polygon clusters.
- Colour, metalness, roughness or glossiness, specular, normal, bump, displacement (1 cm of relief), opacity,
  emission, ambient occlusion and transmission pictures.
- Pictures are looked up from what the file says: the stored path, the path relative to the file, then the picture's name (also with another picture extension) beside the file, in the folders below it (textures, the `.fbm` folder of embedded pictures) and one level up. Pictures that cannot be found are reported as warnings.
- **Megascans files** carry no textures: pictures lying beside the file (or one folder up from a `Var` folder) and
  named after the asset are put on its materials, matching the mesh's level of detail.
- Export reads Cycles Principled materials with their pictures, and colour, transparency and pictures of Softimage's
  own surfaces. Pictures are referenced by path, or embedded on request.

**Cameras, lights and animation**
- Cameras (lens, picture shape, clipping, orthographic), point, directional, spot and area lights (colour, strength,
  cone), facing as in Softimage.
- Whatever moves over the playback range (curves, constraints, chains) is sampled on every frame and imported as
  curves with a key per frame. Camera lens and light strength animation too. Import sets the playback range and rate.

**Characters**
- Skeletons: chains and joint hierarchies export as bones; bones import as nulls.
- Envelopes: weights and the bound pose, both ways. Select the skeleton along with the mesh when exporting a selection.
- Shape keys with their weights and weight animation (applied through the animation mixer on import).
- Neutral poses (exported as the transform they add up to) and vertex creases.

**Instances**
- Export: a Softimage model instance is written as the objects it shows, sharing their meshes with the model. A file
  exported with the model in it comes back into Softimage as the model and real instances of it.
- Import of other programs' files: objects sharing a mesh become Softimage instances. The first one is made a **model**
  holding the mesh (so it gains a level in the hierarchy), the others are instances of that model.
- Objects get a copy of their own instead when their materials differ, when they have children, or when bones or shape
  keys move them. `Instances` set to False gives every object its own copy.

## Limits

- A Softimage instance is drawn by whatever draws model instances: the XsiVulkanViewport add-on has no support for them.
- Geometry clones are exported as separate meshes.
- Chains arrive as nulls moved by keys: the solver, constraints, expressions and rig controls are not carried.
- One envelope per mesh. Dual quaternion skinning comes in as default blending. In-between shapes are left out, and only
  shapes relative to the object are read correctly on export.
- Meshes without envelope or shapes are written as they are shown, deformations included, without geometry subdivision.
- Only a file's first animation take is imported. Material, visibility and other parameter animation is not carried.
- A node with pivots, offsets or pre/post rotation is imported as the transform they add up to.
- Light strength is the file's number divided by 100; programs differ widely in what a strength means.
- Texture tiling and offsets, and per-picture UV sets, are not carried.
- Blender's newer FBX importer ignores metalness pictures in files Blender did not write.
- Undo may not remove everything an import made: delete the objects instead.
- In Softimage's script object model a polygon node's normal leaves user normals out.
- Importing adds materials, which can set off a freeze in Softimage 2015's render core; the XsiVulkanViewport add-on
  contains a workaround.

## Tests

    python tools\xsitest.py test\roundtrip.vbs     scene -> file -> scene inside Softimage
    python tools\xsitest.py test\materials.vbs     materials and pictures through a file
    python tools\xsitest.py test\animation.vbs     cameras, lights, constraints and curves through a file
    python tools\xsitest.py test\characters.vbs    envelopes, chains, shapes, neutral poses through a file
    python tools\xsitest.py test\instances.vbs     model instances through a file, and with instances switched off
    python tools\xsitest.py test\files.vbs         the commands, text files, file names, unreadable files
    python test\interop_blender.py                 Blender -> Softimage -> Blender (set BLENDER if not 5.2)
    python test\interop_instances.py               the same for Blender's linked duplicates

`Application.XsiFbxCopy(File)` copies the selection through a file and reports every difference.
