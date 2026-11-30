"""Blender <-> Softimage through the add-on.
    python test/interop_blender.py
Blender builds a small scene and exports it; Softimage imports it and exports it again; Blender reads that back. What
each of the three sees is compared in Blender's space: every polygon's corners (place, UV, normal, colour) and the hard
edges. Needs Blender (BLENDER, default 5.2) and Softimage."""
import json
import os
import subprocess
import sys
import tempfile

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
blender = os.environ.get('BLENDER', r'C:\Program Files\Blender Foundation\Blender 5.2\blender.exe')

BLENDER_COMMON = r'''
import bpy, json, sys, math
from mathutils import Vector
args = sys.argv[sys.argv.index('--') + 1:]

def dump(path):
    out = {}
    for o in bpy.context.scene.objects:
        if o.type != 'MESH' or o.name == 'tube':
            continue
        m = o.data
        world = o.matrix_world
        turn = world.to_3x3().inverted().transposed()
        uv = m.uv_layers.active
        colour = m.color_attributes[0] if len(m.color_attributes) else None
        polygons = []
        for p in m.polygons:
            corners = []
            for li in p.loop_indices:
                v = m.loops[li].vertex_index
                c = list(world @ m.vertices[v].co)
                c += list(uv.data[li].uv) if uv else [0, 0]
                c += list((turn @ Vector(m.corner_normals[li].vector)).normalized())
                if colour:
                    c += list(colour.data[li if colour.domain == 'CORNER' else v].color)[:3]
                else:
                    c += [1, 1, 1]
                corners.append(c)
            polygons.append(corners)
        sharp = m.attributes.get('sharp_edge')
        hard = []
        for e in m.edges:
            if sharp and sharp.data[e.index].value:
                hard.append([list(world @ m.vertices[e.vertices[0]].co), list(world @ m.vertices[e.vertices[1]].co)])
        out[o.name] = {'polygons': polygons, 'hard': hard}
    others = {}
    scene = bpy.context.scene
    for o in scene.objects:
        if o.type not in ('CAMERA', 'LIGHT') and o.name != 'mover':
            continue
        poses = []
        for frame in (1, 5, 10):
            scene.frame_set(frame)
            m = o.matrix_world
            turn = m.to_3x3()
            poses.append(list(m.translation) + list((turn @ Vector((0, 0, -1))).normalized()) + list((turn @ Vector((0, 1, 0))).normalized()))
        info = {'poses': poses}
        if o.type == 'CAMERA':
            info['angle'] = [o.data.angle_x if o.data.sensor_fit != 'VERTICAL' else 0]
        if o.type == 'LIGHT':
            info['kind'] = o.data.type
            info['colour'] = list(o.data.color)
        others[o.name] = info
    scene.frame_set(1)
    pictures = {}
    for o in scene.objects:
        if o.type != 'MESH':
            continue
        for m in o.data.materials:
            if not m or not m.use_nodes:
                continue
            bsdf = next((n for n in m.node_tree.nodes if n.type == 'BSDF_PRINCIPLED'), None)
            found = {}
            for socket in ('Base Color', 'Roughness', 'Normal', 'Metallic'):
                todo = [l.from_node for l in bsdf.inputs[socket].links] if bsdf else []
                while todo:
                    node = todo.pop()
                    if node.type == 'TEX_IMAGE' and node.image:
                        found[socket] = bpy.path.basename(node.image.filepath).lower()
                    todo += [l.from_node for i in node.inputs for l in i.links]
            pictures[o.name] = found
    moving = []
    tube = scene.objects.get('tube')
    for frame in (1, 5, 10):
        scene.frame_set(frame)
        graph = bpy.context.evaluated_depsgraph_get()
        shown = tube.evaluated_get(graph)
        moving.append([list(shown.matrix_world @ v.co) for v in shown.data.vertices])
    scene.frame_set(1)
    json.dump({'meshes': out, 'others': others, 'pictures': pictures, 'moving': moving}, open(path, 'w'))
'''

BLENDER_MAKE = BLENDER_COMMON + r'''
bpy.ops.wm.read_factory_settings(use_empty=True)
top = bpy.data.objects.new('holder', None)
bpy.context.scene.collection.objects.link(top)
top.location = (1.0, 2.0, 0.5)
top.rotation_euler = (math.radians(20), 0, math.radians(35))

def mesh(name, verts, faces, parent, place, turn):
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    o = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(o)
    o.parent = parent
    o.location = place
    o.rotation_euler = turn
    uv = me.uv_layers.new(name='map1')
    colour = me.color_attributes.new('Col', 'FLOAT_COLOR', 'CORNER')
    for i in range(len(me.loops)):
        uv.data[i].uv = ((i % 5) * 0.2, (i % 7) * 0.125)
        colour.data[i].color = ((i % 4) * 0.25, (i % 3) * 0.5, 0.25, 1)
    for p in me.polygons:
        p.use_smooth = True
    return o

cube = [(-1, -1, -1), (1, -1, -1), (1, 1, -1), (-1, 1, -1), (-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1)]
sides = [(0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]
box = mesh('box', cube, sides, top, (0, 0, 1), (0, math.radians(15), 0))
sharp = box.data.attributes.new('sharp_edge', 'BOOLEAN', 'EDGE')
for e in box.data.edges:
    if set(e.vertices) <= {4, 5, 6, 7}:
        sharp.data[e.index].value = True
five = mesh('five', [(0, 0, 0), (1, 0, 0), (1.5, 1, 0), (0.5, 1.6, 0), (-0.4, 1, 0)], [(0, 1, 2, 3, 4)], box, (3, 0, 0), (math.radians(40), 0, 0))
scene = bpy.context.scene
scene.render.fps = 25
scene.frame_start, scene.frame_end = 1, 10
camera = bpy.data.objects.new('shot', bpy.data.cameras.new('shot'))
scene.collection.objects.link(camera)
camera.location = (7, -6, 4)
camera.rotation_euler = (math.radians(63), math.radians(5), math.radians(47))
camera.data.angle = math.radians(50)
for name, kind, place, turn, colour in (('sun', 'SUN', (0, 0, 5), (30, 20, 10), (1, 0.8, 0.6)), ('spot', 'SPOT', (-3, 2, 6), (25, -35, 0), (0.2, 0.9, 0.4)),
                                        ('bulb', 'POINT', (1, -2, 3), (0, 0, 0), (0.5, 0.5, 1))):
    light = bpy.data.objects.new(name, bpy.data.lights.new(name, kind))
    scene.collection.objects.link(light)
    light.location = place
    light.rotation_euler = tuple(math.radians(a) for a in turn)
    light.data.color = colour
mover = bpy.data.objects.new('mover', None)
scene.collection.objects.link(mover)
for frame in range(1, 11):
    mover.location = (frame * 0.5, math.sin(frame), 1)
    mover.rotation_euler = (math.radians(frame * 7), math.radians(frame * 3), math.radians(frame * 50))
    mover.keyframe_insert('location', frame=frame)
    mover.keyframe_insert('rotation_euler', frame=frame)
    camera.location = (7 - frame * 0.3, -6, 4)
    camera.keyframe_insert('location', frame=frame)

material = bpy.data.materials.new('paint')
material.use_nodes = True
tree = material.node_tree
bsdf = tree.nodes['Principled BSDF']
for socket, name in (('Base Color', 'colour'), ('Roughness', 'rough'), ('Metallic', 'metal'), ('Normal', 'normal')):
    image = bpy.data.images.new(name, 4, 4)
    image.filepath_raw = args[1].replace('blender.fbx', name + '.png')
    image.file_format = 'PNG'
    image.save()
    texture = tree.nodes.new('ShaderNodeTexImage')
    texture.image = image
    if socket == 'Normal':
        bump = tree.nodes.new('ShaderNodeNormalMap')
        tree.links.new(texture.outputs['Color'], bump.inputs['Color'])
        tree.links.new(bump.outputs['Normal'], bsdf.inputs['Normal'])
    else:
        tree.links.new(texture.outputs['Color'], bsdf.inputs[socket])
box.data.materials.append(material)

arm = bpy.data.objects.new('rig', bpy.data.armatures.new('rig'))
scene.collection.objects.link(arm)
arm.location = (-4, -3, 0)
arm.rotation_euler = (0, 0, math.radians(25))
bpy.context.view_layer.objects.active = arm
bpy.ops.object.mode_set(mode='EDIT')
lower = arm.data.edit_bones.new('lower'); lower.head = (0, 0, 0); lower.tail = (0.2, 0, 2)
upper = arm.data.edit_bones.new('upper'); upper.head = (0.2, 0, 2); upper.tail = (0, 0.3, 4); upper.parent = lower
bpy.ops.object.mode_set(mode='OBJECT')
rings, around = 9, 8
verts = [(0.4 * math.cos(a * 2 * math.pi / around), 0.4 * math.sin(a * 2 * math.pi / around), r * 4.0 / (rings - 1)) for r in range(rings) for a in range(around)]
faces = [(r * around + a, r * around + (a + 1) % around, (r + 1) * around + (a + 1) % around, (r + 1) * around + a) for r in range(rings - 1) for a in range(around)]
tube = mesh('tube', verts, faces, arm, (0, 0, 0), (0, 0, 0))
groups = {n: tube.vertex_groups.new(name=n) for n in ('lower', 'upper')}
for i, v in enumerate(verts):
    w = min(max((v[2] - 1.0) / 2.0, 0.0), 1.0)
    groups['lower'].add([i], 1.0 - w, 'REPLACE')
    groups['upper'].add([i], w, 'REPLACE')
modifier = tube.modifiers.new('rig', 'ARMATURE')
modifier.object = arm
tube.shape_key_add(name='Basis', from_mix=False)
bulge = tube.shape_key_add(name='Bulge', from_mix=False)
for i in range(3 * around, 6 * around):
    bulge.data[i].co.x *= 2.0
    bulge.data[i].co.y *= 2.0
for frame in range(1, 11):
    for name, factor in (('lower', 3.0), ('upper', 9.0)):
        bone = arm.pose.bones[name]
        bone.rotation_mode = 'XYZ'
        bone.rotation_euler = (math.radians(frame * factor), math.radians(frame), math.radians(-frame * factor / 2))
        bone.keyframe_insert('rotation_euler', frame=frame)
    bulge.value = (frame - 1) / 9.0
    bulge.keyframe_insert('value', frame=frame)
bpy.context.view_layer.update()
dump(args[0])
bpy.ops.export_scene.fbx(filepath=args[1], mesh_smooth_type='EDGE', colors_type='LINEAR', add_leaf_bones=False, bake_anim=True,
                         bake_anim_use_nla_strips=False, bake_anim_use_all_actions=False, bake_anim_simplify_factor=0.0, path_mode='ABSOLUTE')
'''

BLENDER_READ = BLENDER_COMMON + r'''
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.wm.fbx_import(filepath=args[1], import_colors='LINEAR', anim_offset=0.0)   # (the add-on importer fails on any light)
bpy.context.view_layer.update()
dump(args[0])
'''

# Softimage's side: its world is Y up in decimetres; Blender's is Z up in metres.
XSI_SCRIPT = r'''
On Error Resume Next
Application.DeleteObj "B:Camera_Root"
Application.DeleteObj "B:light"
Err.Clear
vkCount = Application.XsiFbxImport("@IN@")
If Err.Number <> 0 Then Say "FAIL import: " & Err.Description : Err.Clear
Say "     imported " & vkCount & " objects"

Function Num(x)
    Num = Replace(CStr(Round(x, 6)), ",", ".")
End Function
Function Place(vkTransform, vkX, vkY, vkZ)
    Set vkLocal = XSIMath.CreateVector3(vkX, vkY, vkZ)
    Set Place = XSIMath.MapObjectPositionToWorldSpace(vkTransform, vkLocal)
End Function
Function Point(vkP)
    Point = Num(vkP.X / 10) & "," & Num(-vkP.Z / 10) & "," & Num(vkP.Y / 10)
End Function

Set vkDump = CreateObject("Scripting.FileSystemObject").CreateTextFile("@DUMP@", True)
vkDump.Write "{""meshes"":{"
vkFirst = True
For Each vkObject In Application.ActiveProject.ActiveScene.Root.FindChildren("*", "polymsh", "", True)
  If vkObject.Name <> "tube" Then
    Set vkMesh = vkObject.ActivePrimitive.Geometry
    Set vkTransform = vkObject.Kinematics.Global.Transform
    Set vkUv = Nothing : Set vkColour = Nothing
    For Each vkCluster In vkMesh.Clusters
        For Each vkProperty In vkCluster.LocalProperties
            If vkProperty.Type = "uvspace" Then Set vkUv = vkProperty
            If vkProperty.Type = "vertexcolor" Then Set vkColour = vkProperty
        Next
    Next
    If Err.Number <> 0 Then Say "FAIL properties: " & Err.Description : Err.Clear
    ' a node's normal in the object model leaves user normals out: where a mesh has them, they are read from their property
    Set vkNormals = Nothing
    For Each vkCluster In vkMesh.Clusters
        For Each vkProperty In vkCluster.LocalProperties
            If vkProperty.Type = "normal" Then Set vkNormals = vkProperty
        Next
    Next
    Err.Clear
    vkUvData = vkUv.Elements.Array
    vkColourData = vkColour.Elements.Array
    If Err.Number <> 0 Then Say "FAIL UVs or colours of " & vkObject.Name & ": " & Err.Description : Err.Clear
    If Not vkFirst Then vkDump.Write ","
    vkFirst = False
    vkDump.Write """" & vkObject.Name & """:{""polygons"":["
    p = 0
    For Each vkPolygon In vkMesh.Polygons
        If p > 0 Then vkDump.Write ","
        p = p + 1
        vkDump.Write "["
        For i = 0 To vkPolygon.Nodes.Count - 1
            Set vkNode = vkPolygon.Nodes(i)
            Set vkPosition = vkPolygon.Points(i).Position
            Set vkAt = Place(vkTransform, vkPosition.X, vkPosition.Y, vkPosition.Z)
            If vkNormals Is Nothing Then
                vkNode.Normal.Get vkNx, vkNy, vkNz
            Else
                vkStored = vkNormals.Elements(vkNode.Index)
                vkNx = vkStored(0) : vkNy = vkStored(1) : vkNz = vkStored(2)
            End If
            Set vkTip = Place(vkTransform, vkPosition.X + vkNx, vkPosition.Y + vkNy, vkPosition.Z + vkNz)
            vkTip.SubInPlace vkAt
            vkTip.NormalizeInPlace
            n = vkNode.Index
            If i > 0 Then vkDump.Write ","
            vkDump.Write "[" & Point(vkAt) & "," & Num(vkUvData(0, n)) & "," & Num(vkUvData(1, n)) & "," & Num(vkTip.X) & "," & Num(-vkTip.Z) & "," & Num(vkTip.Y) & "," & Num(vkColourData(0, n)) & "," & Num(vkColourData(1, n)) & "," & Num(vkColourData(2, n)) & "]"
        Next
        vkDump.Write "]"
    Next
    vkDump.Write "],""hard"":["
    h = 0
    For Each vkEdge In vkMesh.Edges
        If vkEdge.IsHard Then
            If h > 0 Then vkDump.Write ","
            h = h + 1
            Set vkP0 = vkEdge.Points(0).Position : Set vkP1 = vkEdge.Points(1).Position
            vkDump.Write "[[" & Point(Place(vkTransform, vkP0.X, vkP0.Y, vkP0.Z)) & "],[" & Point(Place(vkTransform, vkP1.X, vkP1.Y, vkP1.Z)) & "]]"
        End If
    Next
    vkDump.Write "]}"
    If Err.Number <> 0 Then Say "FAIL dump of " & vkObject.Name & ": " & Err.Description : Err.Clear
  End If
Next
vkDump.Write "},""others"":{"
vkFirst = True
For Each vkObject In Application.ActiveProject.ActiveScene.Root.FindChildren("*", "", "", True)
    vkKind = vkObject.Type
    If (vkKind = "camera" And vkObject.Name <> "Camera") Or vkKind = "light" Or vkObject.Name = "mover" Then   ' (Camera: the new scene's own)
        If Not vkFirst Then vkDump.Write ","
        vkFirst = False
        vkDump.Write """" & vkObject.Name & """:{""poses"":["
        h = 0
        For Each f In Array(1, 5, 10)
            Application.SetValue "PlayControl.Current", f
            Set vkTransform = vkObject.Kinematics.Global.Transform
            Set vkAt = Place(vkTransform, 0, 0, 0)
            If h > 0 Then vkDump.Write ","
            h = h + 1
            vkDump.Write "[" & Point(vkAt)
            For Each vkAxis In Array(Array(0, 0, -1), Array(0, 1, 0))
                Set vkTip = Place(vkTransform, vkAxis(0), vkAxis(1), vkAxis(2))
                vkTip.SubInPlace vkAt
                vkTip.NormalizeInPlace
                vkDump.Write "," & Num(vkTip.X) & "," & Num(-vkTip.Z) & "," & Num(vkTip.Y)
            Next
            vkDump.Write "]"
        Next
        vkDump.Write "]"
        If vkKind = "camera" Then vkDump.Write ",""angle"":[" & Num(vkObject.ActivePrimitive.Parameters("fov").Value * 3.14159265358979 / 180) & "]"
        If vkKind = "light" Then
            vkType = "POINT"
            If vkObject.ActivePrimitive.Parameters("Type").Value = 1 Then vkType = "SUN"
            If vkObject.ActivePrimitive.Parameters("Type").Value = 2 Then vkType = "SPOT"
            Set vkC = vkObject.Shaders(0).Parameters("color")
            vkDump.Write ",""kind"":""" & vkType & """,""colour"":[" & Num(vkC.Parameters("red").Value) & "," & Num(vkC.Parameters("green").Value) & "," & Num(vkC.Parameters("blue").Value) & "]"
        End If
        vkDump.Write "}"
        If Err.Number <> 0 Then Say "FAIL dump of " & vkObject.Name & ": " & Err.Description : Err.Clear
    End If
Next
Application.SetValue "PlayControl.Current", 1
vkDump.Write "},""moving"":["
Set vkTube = Application.ActiveProject.ActiveScene.Root.FindChild("tube", "polymsh")
h = 0
For Each f In Array(1, 5, 10)
    Application.SetValue "PlayControl.Current", f
    Set vkTransform = vkTube.Kinematics.Global.Transform
    vkData = vkTube.ActivePrimitive.Geometry.Points.PositionArray
    If h > 0 Then vkDump.Write ","
    h = h + 1
    vkDump.Write "["
    For i = 0 To UBound(vkData, 2)
        If i > 0 Then vkDump.Write ","
        vkDump.Write "[" & Point(Place(vkTransform, vkData(0, i), vkData(1, i), vkData(2, i))) & "]"
    Next
    vkDump.Write "]"
    If Err.Number <> 0 Then Say "FAIL dump of the tube: " & Err.Description : Err.Clear
Next
Application.SetValue "PlayControl.Current", 1
vkDump.Write "]}"
vkDump.Close
vkOk = Application.XsiFbxExport("@OUT@", False)
If Err.Number <> 0 Then Say "FAIL export: " & Err.Description : Err.Clear
Say "     exported " & vkOk
'''

failures = 0


def check(ok, what):
    global failures
    print(('ok   ' if ok else 'FAIL ') + what)
    failures += not ok


def polygons(mesh):
    # polygons in any order; each from whichever of its corners sorts first, keeping the winding
    out = []
    for p in mesh['polygons']:
        keys = [tuple(round(v, 3) for v in c[:3]) for c in p]
        at = keys.index(min(keys))
        out.append(p[at:] + p[:at])
    return sorted(out, key=lambda p: [tuple(round(v, 3) for v in c[:3]) for c in p])


def edges(mesh):
    return sorted(sorted(tuple(round(v, 3) for v in end) for end in e) for e in mesh['hard'])


def compare_others(name, a, b):
    check(sorted(a) == sorted(b), '%s: the same cameras, lights and movers %s' % (name, sorted(b)))
    for what in sorted(a):
        if what not in b:
            continue
        for label, first, last in (('place', 0, 3), ('facing', 3, 9)):
            if label == 'facing' and a[what].get('kind') == 'POINT':
                continue
            worst = max(abs(p[i] - q[i]) for p, q in zip(a[what]['poses'], b[what]['poses']) for i in range(first, last))
            check(worst < 0.002, '%s %s: %s at frames 1, 5 and 10 (largest difference %.5f)' % (name, what, label, worst))
        for key in ('angle', 'colour'):
            if key in a[what]:
                worst = max(abs(x - y) for x, y in zip(a[what][key], b[what].get(key, [99] * 3)))
                check(worst < 0.002, '%s %s: %s %s' % (name, what, key, b[what].get(key)))
        if 'kind' in a[what]:
            check(a[what]['kind'] == b[what].get('kind'), '%s %s: a %s light' % (name, what, b[what].get('kind')))


def compare_moving(name, a, b):
    moved = max(abs(x - y) for p, q in zip(a[0], a[2]) for x, y in zip(p, q))
    same = len(a) == len(b) and all(len(p) == len(q) for p, q in zip(a, b))
    worst = max(abs(x - y) for f, g in zip(a, b) for p, q in zip(f, g) for x, y in zip(p, q)) if same else 99
    check(same and moved > 0.5 and worst < 0.003, '%s: the rigged tube\'s points at frames 1, 5 and 10 (largest difference %.5f, movement %.2f)' % (name, worst, moved))


def compare(name, a, b):
    check(sorted(a) == sorted(b), '%s: the same meshes %s' % (name, sorted(b)))
    for mesh in sorted(a):
        if mesh not in b:
            continue
        x, y = polygons(a[mesh]), polygons(b[mesh])
        if [len(p) for p in x] != [len(p) for p in y]:
            check(False, '%s %s: polygon sizes %s, then %s' % (name, mesh, [len(p) for p in x], [len(p) for p in y]))
            continue
        for label, first, last in (('places', 0, 3), ('UVs', 3, 5), ('normals', 5, 8), ('colours', 8, 11)):
            worst = max(abs(c[i] - d[i]) for p, q in zip(x, y) for c, d in zip(p, q) for i in range(first, last))
            check(worst < 0.002, '%s %s: %s (largest difference %.5f)' % (name, mesh, label, worst))
        check(edges(a[mesh]) == edges(b[mesh]), '%s %s: hard edges (%d, then %d)' % (name, mesh, len(a[mesh]['hard']), len(b[mesh]['hard'])))


work = tempfile.mkdtemp(prefix='xsifbx_interop_')
path = lambda n: os.path.join(work, n)


def run_blender(code, *args):
    script = path('b.py')
    open(script, 'w').write(code)
    r = subprocess.run([blender, '-b', '--factory-startup', '--python-exit-code', '1', '--python', script, '--', *args], capture_output=True, text=True, errors='replace', timeout=300)
    if r.returncode:
        print(r.stdout[-3000:], r.stderr[-3000:])
        sys.exit('Blender failed')


run_blender(BLENDER_MAKE, path('made.json'), path('blender.fbx'))
test = path('xsi.vbs')
open(test, 'w').write(XSI_SCRIPT.replace('@IN@', path('blender.fbx')).replace('@DUMP@', path('xsi.json')).replace('@OUT@', path('xsi.fbx')))
r = subprocess.run([sys.executable, os.path.join(root, 'tools', 'xsitest.py'), test], capture_output=True, text=True, errors='replace')
print('\n'.join(l for l in r.stdout.split('\n') if l.startswith(('FAIL', '     ', '  log: \' ', 'test'))))
check(r.returncode == 0, 'Softimage imported and exported')
made = json.load(open(path('made.json')))
seen = json.load(open(path('xsi.json')))
compare('Blender -> Softimage', made['meshes'], seen['meshes'])
compare_others('Blender -> Softimage', made['others'], seen['others'])
compare_moving('Blender -> Softimage', made['moving'], seen['moving'])
run_blender(BLENDER_READ, path('back.json'), path('xsi.fbx'))
back = json.load(open(path('back.json')))
back['others'].pop('Camera', None)   # the new Softimage scene's own camera, exported with the rest
compare('... -> Blender', made['meshes'], back['meshes'])
compare_others('... -> Blender', made['others'], back['others'])
compare_moving('... -> Blender', made['moving'], back['moving'])
# (Blender's newer importer takes a metalness picture only from files Blender wrote itself; the file carries it)
sent = {k: v for k, v in made['pictures'].get('box', {}).items() if k != 'Metallic'}
got = {k: v for k, v in back['pictures'].get('box', {}).items() if k != 'Metallic'}
check(len(sent) == 3 and sent == got, 'the textures arrive back in Blender: %s, sent %s' % (got, sent))
print('interop test OK' if not failures else 'interop test FAILED (%d)' % failures)
print('files kept in', work)
sys.exit(1 if failures else 0)
