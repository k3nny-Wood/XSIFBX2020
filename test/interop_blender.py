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
        if o.type != 'MESH':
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
    json.dump(out, open(path, 'w'))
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
bpy.context.view_layer.update()
dump(args[0])
bpy.ops.export_scene.fbx(filepath=args[1], mesh_smooth_type='EDGE', colors_type='LINEAR', add_leaf_bones=False, bake_anim=False)
'''

BLENDER_READ = BLENDER_COMMON + r'''
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=args[1], colors_type='LINEAR')
bpy.context.view_layer.update()
dump(args[0])
'''

# Softimage's side: its world is Y up in decimetres; Blender's is Z up in metres.
XSI_SCRIPT = r'''
On Error Resume Next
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
vkDump.Write "{"
vkFirst = True
For Each vkObject In Application.ActiveProject.ActiveScene.Root.FindChildren("*", "polymsh", "", True)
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
Next
vkDump.Write "}"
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
compare('Blender -> Softimage', made, json.load(open(path('xsi.json'))))
run_blender(BLENDER_READ, path('back.json'), path('xsi.fbx'))
compare('... -> Blender', made, json.load(open(path('back.json'))))
print('interop test OK' if not failures else 'interop test FAILED (%d)' % failures)
print('files kept in', work)
sys.exit(1 if failures else 0)
