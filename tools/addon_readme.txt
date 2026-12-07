XsiFbx 1.0 - FBX 2020 and glTF / GLB import and export for Autodesk Softimage 2015 SP2 (64 bit, Windows)

INSTALL
  Drag the .xsiaddon file into a Softimage 3D view (or File > Add-On > Install), choose the User location, and
  restart Softimage. Nothing else needs to be installed.
  This is a separate add-on: Softimage's own FBX plug-in stays as it is.

USE
  File > Export > XsiExport...           glTF (.glb, .gltf) or FBX by the file's type; writes the selected objects and their children
                                         (with nothing selected, every mesh, null, model, camera and light under the scene root).
                                         glTF packs roughness, metallic and occlusion pictures into one, as the format wants.
  File > Import > XsiImport...           FBX, glTF and GLB: asks for the file (the reader follows its type) and the options
                                         (Materials: Cycles Principled BSDF, Softimage Phong, None or Vulkan PBR; pictures
                                         beside the file; animation; instances), then builds the objects under the scene root.
                                         glTF: hierarchy, meshes, UVs, materials with their pictures (the Vulkan PBR node of
                                         the XsiVulkanViewport add-on, Cycles or Phong), cameras, lights, skins, morph
                                         targets and the first animation.
  From a script:
    Application.XsiFbxImportGltf File, MaterialType   (3 = Vulkan PBR, the default)
    Application.XsiExportGltf File, SelectionOnly, Animation
    Application.XsiFbxExport File, SelectionOnly, Ascii, EmbedTextures, Animation
    Application.XsiFbxImport File, Materials, FindTextures, Animation, Instances, MaterialType
    (MaterialType 0 = Cycles Principled BSDF, 1 = Softimage Phong)

  Files are written Y up, in centimetres, as binary FBX 2020 (or text). Import converts other up axes and units.
  Carried: hierarchy and transforms, polygon meshes (UV sets, vertex colours, hard edges, creases, normals),
  materials and textures (Cycles Principled BSDF when the Sycles add-on is installed, or Softimage Phong: your choice on import), cameras,
  lights, animation (sampled per frame), skeletons and envelopes, shape keys, model instances.
  Quixel Megascans files: pictures lying beside the file are put on the materials.
  The full list is in the README of the source repository.

REMOVE
  Close Softimage, then delete the XsiFbx folder from your Addons folder.

GOOD TO KNOW
  - Built on Autodesk's FBX SDK 2020.3.11, which is built into the add-on.
  - No Softimage file is changed. Tested only with Softimage 2015 SP2 on Windows 11. Provided as is, without warranty.

Source: https://github.com/k3nny-Wood/XSIFBX2020

COPYRIGHT NOTICE
  This software contains Autodesk® FBX® code developed by Autodesk, Inc. Copyright 2019 Autodesk, Inc. All rights, reserved. Such code is provided “as is” and Autodesk, Inc. disclaims any and all warranties, whether express or implied, including without limitation the implied warranties of merchantability, fitness for a particular purpose or non-infringement of third party rights. In no event shall Autodesk, Inc. be liable for any direct, indirect, incidental, special, exemplary, or consequential damages (including, but not limited to, procurement of substitute goods or services; loss of use, data, or profits; or business interruption) however caused and on any theory of liability, whether in contract, strict liability, or tort (including negligence or otherwise) arising in any way out of such code.
