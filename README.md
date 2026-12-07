# XsiFbx

FBX and glTF / GLB import and export for Softimage 2015 SP2 (FBX through Autodesk's current FBX SDK). It is a separate add-on:
Softimage's own FBX plug-in stays as it is.

## Build

Needs Softimage 2015 SP2 with its SDK, the **FBX SDK 2020.3.11** (installed separately; set `FBXSDK_ROOT` if it is
elsewhere) and Visual Studio 2022 with compiler **14.44** or newer, which the FBX SDK's libraries require.

    build.bat

The add-on is written to `workgroup\Addons\XsiFbx`. In Softimage, connect the `workgroup` folder in
**File > Plug-in Manager > Workgroups**.

## Use

- **File > Export > XsiExport...** is the one export for glTF, GLB and FBX. It asks for the file in one Save dialog and the writer
  follows the file's type (`.glb`, `.gltf`, `.fbx`). It writes the selected objects and their children; with nothing selected, every
  mesh, null, model, camera and light under the scene root. See [glTF export](#gltf-export) for glTF; `XsiFbxExport` is the FBX
  writer it calls.
- **File > Import > XsiImport...** is the one import for FBX, glTF and GLB. It asks for the file, picks the reader by the
  file's type, and opens the options page (the **Materials** type: Cycles Principled BSDF, Softimage Phong, none or Vulkan
  PBR; pictures beside the file; animation; keep instances), then builds the file's objects under the scene root. Cancel
  stops the import. A `.fbx` goes to `XsiFbxImport`, a `.gltf` (with its `.bin` and pictures) or `.glb` to
  `XsiFbxImportGltf` (see [glTF import](#gltf-import)). From a script `Application.XsiImport File` does the same without
  the options page; `MaterialType` 0 is Cycles Principled BSDF, 1 Softimage Phong, 2 none, 3 Vulkan PBR.
- Scripting:
  - `Application.XsiFbxImportGltf File, MaterialType` (0 Cycles Principled BSDF, 1 Softimage Phong, 2 none, 3 Vulkan PBR, the default)
  - `Application.XsiFbxExport File, SelectionOnly, Ascii, EmbedTextures, Animation`
  - `Application.XsiFbxImport File, Materials, FindTextures, Animation, Instances, MaterialType`

Files are written Y up, in centimetres, as binary FBX 2020 (or text). Import reads whatever the SDK reads and converts
other up axes and units. A Softimage unit counts as 10 cm unless the import or export page says otherwise ("One unit is (cm)": 1 for centimetres, 10 for decimetres, 100 for metres; the commands take `CentimetresPerUnit`).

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

## glTF export

`.glb` writes one file with everything inside; `.gltf` writes the JSON, a `.bin` and the pictures in a `<name>_textures` folder.
From a script: `Application.XsiExportGltf File, SelectionOnly, Animation` (or `Application.XsiExport File, SelectionOnly, Animation`,
which picks FBX or glTF by the file's type). Y up, metres (1 unit = 0.1 m), the same objects as the FBX export (the selection, or
everything without one).

- **Carried:** hierarchy and transforms, meshes (polygons are triangulated; one vertex per place, normal, UV and colour; smooth
  normals that stop at hard edges where the mesh has none of its own; two UV sets; vertex colours; one primitive per material),
  cameras, point, spot and directional lights (as candela and lux, the reverse of the import), skins (the four strongest joints per
  vertex, inverse bind matrices), shape keys with their weights, and the animation (transforms and shape weights, a key per frame).
- **Materials** are read from the Vulkan PBR node, the Cycles Principled BSDF (also through Separate Color, Invert and Mix Color
  nodes) or Softimage's own surfaces, and written in glTF's metallic-roughness model. **Pictures are packed as glTF wants them:**
  separate roughness (or glossiness, inverted), metallic and occlusion pictures become one picture with occlusion in red,
  roughness in green and metallic in blue (a roughness value with no picture is written into green as a constant, and so on);
  an opacity picture becomes the alpha of the colour picture. A packed picture (the Vulkan node's ORM input, or a glTF import)
  is used as it is. PNG and JPEG pictures are copied as they are, other types are converted to PNG.
- Written as extensions where needed: KHR_lights_punctual, KHR_materials_emissive_strength (emission above 1), KHR_materials_ior,
  KHR_materials_transmission, KHR_materials_specular. Alpha mode (blend, or mask with its cutoff) follows the Vulkan node's setting,
  or opacity below 1.
- **Not written:** bump, displacement, specular and transmission pictures; texture tiling and offsets; area lights (written as point
  lights); the animation of camera lenses and light strengths; model instances become separate nodes that share their mesh.
- **Scale and placement:** Softimage passes a parent's scale on to its children without shearing them; glTF multiplies the transforms,
  which shears a rotated child of a non-uniformly scaled parent. The exporter checks where Softimage really puts every object and,
  where the plain product would differ, writes the object's transform relative to its parent when that is exact, or else moves it
  out to the root with its world transform (the log counts these). An object picked from inside a parent that is not exported is
  written at its world position. Animated nodes keep their own curves.
- Checked by importing the files in Blender: the packed picture splits into Roughness (green) and Metallic (blue), pictures, alpha
  modes, skins with their animation and shape keys come through.

## glTF import

Reads glTF 2.0 (`.gltf` and `.glb`) through the same exchange form as FBX, so objects are built the same way. The file's metres
become Softimage units (1 m = 10 units, or what "One unit is (cm)" says).

- **Carried:** the node hierarchy with its transforms, meshes (every primitive becomes polygons on one mesh, one material
  slot per primitive; vertices at the same place are joined, normals and UVs stay per corner; a primitive without normals
  is flat shaded), two UV sets, vertex colours, strips and fans, sparse accessors, cameras, KHR_lights_punctual lights
  (candela and lux are converted to Softimage's intensity as the Sycles add-on reads it: point and spot
  lights `cd x 4 pi / 683 / 250`, directional lights `lux / 683`, with 683 lumens per watt and 250 watts per unit).
- **KHR_texture_transform** (offset, rotation, scale, i.e. tiling) is worked into the UVs of the polygons that use the
  material, so a material's pictures should share one transform; when they differ the base colour's is used and a warning
  says so. A transform that names another UV set uses the first.
- **Skins:** a skinned mesh becomes an envelope on the joint nodes (up to 8 influences per vertex, weights normalised), bound in
  the pose the file's inverse bind matrices give. Like glTF, the mesh node's own transform does not move a skinned mesh: its
  points are stored in the node's space so that the result looks as in the file.
- **Morph targets** become shape keys (names from `extras.targetNames`) with the weights of the mesh or node; their weight
  animation comes through the animation mixer. Position offsets only: normal and tangent targets are not read.
- **Animation:** the first animation of the file (translation, rotation, scale and morph weights; step, linear and cubic
  spline interpolation) is sampled at 30 frames a second, one key per frame, and the playback range is set to it. Only
  the first animation is imported (the rest are reported).
- **Materials** (the **Materials** type on the options page, default Vulkan PBR):
  - **Vulkan PBR** builds the node of the XsiVulkanViewport add-on with glTF's inputs: base colour picture, the packed
    occlusion/roughness/metallic picture, normal picture and scale, occlusion picture and strength, emissive picture, colour
    and strength, alpha mode (opaque, mask with its cutoff, blend), opacity, IOR, specular, transmission. Without that add-on
    the Cycles kind (or Phong) is made instead. A base colour factor tints a picture on the base colour.
  - Cycles Principled BSDF and Softimage Phong use what they can read. For Cycles that is colours, factors, the base colour,
    normal and emission pictures, the packed picture (split with a Separate Color node: green to Roughness, blue to
    Metallic; the roughness and metallic factors are then 1) and the occlusion picture (its red channel, multiplied
    into the base colour). Softimage Phong takes the colour and normal pictures only.
- **Pictures** held inside the file are written to a `<file>_textures` folder beside it (Softimage needs files); other
  pictures are found by their path relative to the file. WebP and KTX2 pictures are not readable by Softimage and are noted.
- **Not carried:** Draco and meshopt compression (the import stops), material variants, other
  material extensions (noted), point and line primitives, second UV sets for pictures, animation of cameras, lights and
  materials (KHR_animation_pointer), animations after the first.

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

### Clearcoat, sheen, anisotropy and the colour factor
glTF's KHR_materials_clearcoat, KHR_materials_sheen and KHR_materials_anisotropy are read and written (factors only: their pictures
are not read). They set the Principled BSDF's Coat, Sheen and Anisotropic inputs, or the Vulkan PBR node's `coat`, `sheen` and
`anisotropy` inputs. A material's baseColorFactor now multiplies its colour picture (a MixColor Multiply node in Cycles, the node's
`albedo_tint` in the Vulkan PBR kind); before, the factor was lost when a picture was wired.

## Copyright notice

This software contains Autodesk® FBX® code developed by Autodesk, Inc. Copyright 2019 Autodesk, Inc. All rights, reserved. Such code is provided “as is” and Autodesk, Inc. disclaims any and all warranties, whether express or implied, including without limitation the implied warranties of merchantability, fitness for a particular purpose or non-infringement of third party rights. In no event shall Autodesk, Inc. be liable for any direct, indirect, incidental, special, exemplary, or consequential damages (including, but not limited to, procurement of substitute goods or services; loss of use, data, or profits; or business interruption) however caused and on any theory of liability, whether in contract, strict liability, or tort (including negligence or otherwise) arising in any way out of such code.
