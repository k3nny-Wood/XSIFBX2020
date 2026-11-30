"""Blender <-> Softimage: objects sharing a mesh.
    python test/interop_instances.py
Blender builds linked duplicates and exports them; Softimage imports them as instances and exports them again; Blender
reads that back. Compared are where every object's points are, and how many meshes there really are.
Needs Blender (BLENDER, default 5.2) and Softimage."""
import json
import os
import subprocess
import sys
import tempfile

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
blender = os.environ.get('BLENDER', r'C:\Program Files\Blender Foundation\Blender 5.2\blender.exe')

COMMON = r'''
import bpy, json, sys, math
args = sys.argv[sys.argv.index('--') + 1:]

def dump(path):
    places, data = {}, set()
    for frame in (1, 10):
        bpy.context.scene.frame_set(frame)
        for o in bpy.context.scene.objects:
            if o.type != 'MESH':
                continue
            data.add(o.data.name)
            points = sorted([round(c, 4) for c in o.matrix_world @ v.co] for v in o.data.vertices)
            colour = o.material_slots[0].material.name if len(o.material_slots) and o.material_slots[0].material else ''
            places.setdefault(o.name, []).append({'points': points, 'material': colour})
    json.dump({'objects': places, 'meshes': len(data)}, open(path, 'w'))
'''

MAKE = COMMON + r'''
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.frame_start, scene.frame_end = 1, 10
cube = [(-1, -1, -1), (1, -1, -1), (1, 1, -1), (-1, 1, -1), (-1, -1, 1), (1, -1, 1), (1, 1, 2), (-1, 1, 1)]
sides = [(0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]
data = bpy.data.meshes.new('post')
data.from_pydata(cube, [], sides)
red, blue = bpy.data.materials.new('red'), bpy.data.materials.new('blue')
data.materials.append(red)
holder = bpy.data.objects.new('holder', None)
scene.collection.objects.link(holder)
holder.location, holder.rotation_euler = (0, 6, 1), (0, 0, math.radians(30))

def add(name, parent, place, turn, size):
    o = bpy.data.objects.new(name, data)
    scene.collection.objects.link(o)
    o.parent, o.location, o.scale = parent, place, size
    o.rotation_euler = tuple(math.radians(a) for a in turn)
    return o

add('post1', None, (0, 0, 0), (0, 0, 0), (1, 1, 1))
add('post2', None, (5, 0, 0), (0, 0, 45), (2, 1, 1))
three = add('post3', holder, (-5, 1, 0), (20, 0, 0), (1, 1, 1))
painted = add('painted', None, (10, 0, 0), (0, 0, 0), (1, 1, 1))
painted.material_slots[0].link = 'OBJECT'
painted.material_slots[0].material = blue
carrier = add('carrier', None, (15, 0, 0), (0, 0, 10), (1, 1, 1))
tag = bpy.data.objects.new('tag', None)
scene.collection.objects.link(tag)
tag.parent = carrier
for frame in range(1, 11):
    three.location = (-5, 1, frame * 0.3)
    three.keyframe_insert('location', frame=frame)
bpy.context.view_layer.update()
dump(args[0])
bpy.ops.export_scene.fbx(filepath=args[1], add_leaf_bones=False, bake_anim=True, bake_anim_use_nla_strips=False,
                         bake_anim_use_all_actions=False, bake_anim_simplify_factor=0.0)
'''

READ = COMMON + r'''
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.wm.fbx_import(filepath=args[1], anim_offset=0.0)
bpy.context.view_layer.update()
dump(args[0])
'''

XSI = r'''
On Error Resume Next
vkCount = Application.XsiFbxImport("@IN@")
If Err.Number <> 0 Then Say "FAIL import: " & Err.Description : Err.Clear
Set vkRoot = Application.ActiveProject.ActiveScene.Root
Function Num(x)
    Num = Replace(CStr(Round(x, 5)), ",", ".")
End Function
' a mesh's points as an object (its own, or an instance showing it) places them, in Blender's space
Function Points(vkPlace, vkMesh)
    Set vkT = vkPlace.Kinematics.Global.Transform
    vkData = vkMesh.ActivePrimitive.Geometry.Points.PositionArray
    r = ""
    For i = 0 To UBound(vkData, 2)
        Set p = XSIMath.MapObjectPositionToWorldSpace(vkT, XSIMath.CreateVector3(vkData(0, i), vkData(1, i), vkData(2, i)))
        If i > 0 Then r = r & ","
        r = r & "[" & Num(p.X / 10) & "," & Num(-p.Z / 10) & "," & Num(p.Y / 10) & "]"
    Next
    Points = "{""points"":[" & r & "],""material"":""" & vkMesh.Material.Name & """}"
End Function
Set vkSeen = CreateObject("Scripting.Dictionary")
vkMeshes = vkRoot.FindChildren("*", "polymsh", "", True).Count
vkInstances = 0
For Each f In Array(1, 10)
    Application.SetValue "PlayControl.Current", f
    For Each o In vkRoot.FindChildren("*", "", "", True)
        Set vkShown = Nothing
        If o.Type = "polymsh" Then Set vkShown = o
        If o.Type = "#model" Then
            If o.ModelKind = 2 Then
                Set vkShown = o.InstanceMaster.FindChildren("*", "polymsh", "", True)(0)
                If f = 1 Then vkInstances = vkInstances + 1
            End If
        End If
        If Not vkShown Is Nothing Then
            vkEntry = Points(o, vkShown)
            If vkSeen.Exists(o.Name) Then vkSeen(o.Name) = vkSeen(o.Name) & "," & vkEntry Else vkSeen.Add o.Name, vkEntry
        End If
        If Err.Number <> 0 Then Say "FAIL dump of " & o.Name & ": " & Err.Description : Err.Clear
    Next
Next
Application.SetValue "PlayControl.Current", 1
Set vkDump = CreateObject("Scripting.FileSystemObject").CreateTextFile("@DUMP@", True)
vkDump.Write "{""meshes"":" & vkMeshes & ",""instances"":" & vkInstances & ",""objects"":{"
vkFirst = True
For Each n In vkSeen.Keys
    If Not vkFirst Then vkDump.Write ","
    vkFirst = False
    vkDump.Write """" & n & """:[" & vkSeen(n) & "]"
Next
vkDump.Write "}}"
vkDump.Close
vkOk = Application.XsiFbxExport("@OUT@", False)
If Err.Number <> 0 Then Say "FAIL export: " & Err.Description : Err.Clear
'''

failures = 0


def check(ok, what):
    global failures
    print(('ok   ' if ok else 'FAIL ') + what)
    failures += not ok


def distance(a, b):
    """The largest distance from a point of either set to the nearest of the other."""
    one = lambda p, q: max(min(max(abs(x - y) for x, y in zip(m, n)) for n in q) for m in p)
    return max(one(a, b), one(b, a))


work = tempfile.mkdtemp(prefix='xsifbx_instances_')
path = lambda n: os.path.join(work, n)


def run_blender(code, *args):
    script = path('b.py')
    open(script, 'w').write(code)
    r = subprocess.run([blender, '-b', '--factory-startup', '--python-exit-code', '1', '--python', script, '--', *args], capture_output=True, text=True, errors='replace', timeout=300)
    if r.returncode:
        print(r.stdout[-3000:], r.stderr[-3000:])
        sys.exit('Blender failed')


run_blender(MAKE, path('made.json'), path('blender.fbx'))
test = path('xsi.vbs')
open(test, 'w').write(XSI.replace('@IN@', path('blender.fbx')).replace('@DUMP@', path('xsi.json')).replace('@OUT@', path('xsi.fbx')))
r = subprocess.run([sys.executable, os.path.join(root, 'tools', 'xsitest.py'), test], capture_output=True, text=True, errors='replace')
print('\n'.join(l for l in r.stdout.split('\n') if l.startswith(('FAIL', '     ', '  log: \' ', 'test'))))
check(r.returncode == 0, 'Softimage imported and exported')
made = json.load(open(path('made.json')))
seen = json.load(open(path('xsi.json')))
# post1, post2 and post3 share one mesh; "painted" has its own material and "carrier" has a child: those get their own
check(seen['meshes'] == 3 and seen['instances'] == 2, 'Softimage: 3 meshes and 2 instances (%d and %d)' % (seen['meshes'], seen['instances']))
check(sorted(seen['objects']) == sorted(made['objects']), 'Softimage: the same objects %s' % sorted(seen['objects']))
for name, frames in sorted(made['objects'].items()):
    got = seen['objects'].get(name)
    if got:
        worst = max(distance(a['points'], b['points']) for a, b in zip(frames, got))
        check(worst < 0.002, 'Blender -> Softimage %s: points at frames 1 and 10 (largest difference %.5f)' % (name, worst))
        check(got[0]['material'].startswith(frames[0]['material']), 'Blender -> Softimage %s: material %s' % (name, got[0]['material']))

run_blender(READ, path('back.json'), path('xsi.fbx'))
back = json.load(open(path('back.json')))
check(back['meshes'] == 3, '... -> Blender: 3 meshes again (%d)' % back['meshes'])
check(len(back['objects']) == len(made['objects']), '... -> Blender: %d mesh objects' % len(back['objects']))
for name, frames in sorted(made['objects'].items()):
    worst, who = min((max(distance(a['points'], b['points']) for a, b in zip(frames, other)), n) for n, other in back['objects'].items())
    check(worst < 0.002, '... -> Blender %s: found as %s (largest difference %.5f)' % (name, who, worst))
print('instance interop test OK' if not failures else 'instance interop test FAILED (%d)' % failures)
print('files kept in', work)
sys.exit(1 if failures else 0)
