' The commands as a user calls them: whole scene and selection, binary and text files, and files that cannot be read.
Sub Expect(vkOk, vkWhat)
    If Err.Number <> 0 Then Say "FAIL " & vkWhat & ": " & Err.Description : Err.Clear : Exit Sub
    If vkOk Then Say "ok   " & vkWhat Else Say "FAIL " & vkWhat
End Sub
On Error Resume Next
Set vkFs2 = CreateObject("Scripting.FileSystemObject")
Set vkRoot = Application.ActiveProject.ActiveScene.Root
Set vkA = vkRoot.AddGeometry("Cube", "MeshSurface", "first")
Set vkB = vkRoot.AddGeometry("Sphere", "MeshSurface", "second")
vkA.posx.Value = 3
vkPoints = vkB.ActivePrimitive.Geometry.Points.Count

vkText = Replace("@FILE@", ".fbx", "_text.fbx")
Application.DeselectAll
vkDone = Application.XsiFbxExport(vkText, False, True)
Expect vkDone And vkFs2.FileExists(vkText), "the whole scene written as text"
vkHead = vkFs2.OpenTextFile(vkText).ReadLine
Expect Left(vkHead, 5) = "; FBX", "a text file: " & vkHead

vkOne = Replace("@FILE@", ".fbx", " one " & ChrW(233) & ".fbx")
Application.SelectObj "first"
vkDone = Application.XsiFbxExport(vkOne)
Expect vkDone And vkFs2.FileExists(vkOne), "the selection written to a name with a space and an accent"

Application.NewScene , False
Err.Clear
Set vkRoot = Application.ActiveProject.ActiveScene.Root
vkCount = Application.XsiFbxImport(vkText)
Expect vkCount = 6, "the meshes, the camera rig and the light from the text file (" & vkCount & ")"
Expect vkRoot.FindChild("second").ActivePrimitive.Geometry.Points.Count = vkPoints, "the sphere's points"
Expect Abs(vkRoot.FindChild("first").posx.Value - 3) < 0.0001, "the cube's place"
vkCount = Application.XsiFbxImport(vkOne)
Expect vkCount = 1, "one object from the selection's file (" & vkCount & ")"

vkCount = Application.XsiFbxImport("@FILE@.missing")
Expect vkCount = -1, "a missing file is refused (" & vkCount & ")"
vkJunk = Replace("@FILE@", ".fbx", "_junk.fbx")
vkFs2.CreateTextFile(vkJunk, True).WriteLine "this is not a model"
vkCount = Application.XsiFbxImport(vkJunk)
Expect vkCount = -1, "a file that is not FBX is refused (" & vkCount & ")"
