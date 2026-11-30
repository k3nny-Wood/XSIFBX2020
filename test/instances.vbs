' Model instances through a file and back: moved, scaled, animated, parented, nested, with a shape key inside; an
' instance exported without its model; and an import with instances switched off.
Sub Expect(vkOk, vkWhat)
    If Err.Number <> 0 Then Say "FAIL " & vkWhat & ": " & Err.Description : Err.Clear : Exit Sub
    If vkOk Then Say "ok   " & vkWhat Else Say "FAIL " & vkWhat
End Sub
Function Count(vkType)
    Count = Application.ActiveProject.ActiveScene.Root.FindChildren("*", vkType, "", True).Count
End Function
' one line per object of the scene: where it is at a frame, and for an instance what it copies
Function Picture()
    Dim vkText, vkO, vkT, f
    On Error Resume Next
    For Each f In Array(1, 6, 11)
        Application.SetValue "PlayControl.Current", f
        For Each vkO In Application.ActiveProject.ActiveScene.Root.FindChildren("*", "", "", True)
            If (vkO.Type = "null" Or vkO.Type = "#model" Or vkO.Type = "polymsh") And Left(vkO.Name, 6) <> "Camera" Then
                Set vkT = vkO.Kinematics.Global.Transform
                vkText = vkText & f & " " & vkO.FullName & " " & vkO.Type & " at " & Num(vkT.PosX) & Num(vkT.PosY) & Num(vkT.PosZ) & "turn " & Num(vkO.Kinematics.Global.Parameters("roty").Value) & "size " & Num(vkT.SclX)
                If vkO.Type = "#model" Then
                    If vkO.ModelKind = 2 Then vkText = vkText & "instance of " & vkO.InstanceMaster.FullName
                End If
                If vkO.Type = "polymsh" Then vkText = vkText & "points " & vkO.ActivePrimitive.Geometry.Points.Count & " first " & Num(vkO.ActivePrimitive.Geometry.Points(0).Position.X) & "material " & vkO.Material.Name
                If Err.Number <> 0 Then vkText = vkText & " error " & Err.Description : Err.Clear
                vkText = vkText & ";"
            End If
        Next
    Next
    Application.SetValue "PlayControl.Current", 1
    Picture = Sorted(vkText)
End Function
Function Num(v)
    Dim r
    r = Round(v, 3)
    If r = 0 Then r = 0
    Num = r & " "
End Function
Function Sorted(vkText)
    Dim a, i, j, t
    a = Split(vkText, ";")
    For i = 0 To UBound(a) - 1
        For j = i + 1 To UBound(a)
            If a(j) < a(i) Then t = a(i) : a(i) = a(j) : a(j) = t
        Next
    Next
    Sorted = Join(a, vbLf)
End Function
Sub Differ(vkA, vkB, vkWhat)
    Dim a, b, i, n
    a = Split(vkA, vbLf) : b = Split(vkB, vbLf)
    Expect vkA = vkB, vkWhat & " (" & UBound(a) & " lines)"
    If vkA = vkB Then Exit Sub
    If UBound(a) <> UBound(b) Then Say "     " & UBound(a) & " lines, then " & UBound(b)
    n = 0
    For i = 0 To UBound(a)
        If i <= UBound(b) Then
            If a(i) <> b(i) And n < 8 Then Say "     was " & a(i) : Say "     now " & b(i) : n = n + 1
        End If
    Next
End Sub

On Error Resume Next
Set vkRoot = Application.ActiveProject.ActiveScene.Root
Application.SetValue "PlayControl.Out", 11
Application.SetValue "PlayControl.In", 1
Err.Clear

Set vkChair = vkRoot.AddModel(, "chair")
Set vkSeat = vkChair.AddGeometry("Cube", "MeshSurface")
vkSeat.Name = "seat"
vkSeat.Kinematics.Local.Parameters("posy").Value = 1
Set vkMaterial = vkSeat.AddMaterial("Phong")
vkMaterial.Name = "red"
Set vkLeg = vkSeat.AddNull("leg")
vkLeg.Kinematics.Local.Parameters("posx").Value = 3
Set vkSoft = vkChair.AddGeometry("Cube", "MeshSurface")
vkSoft.Name = "cushion"
vkSoft.Kinematics.Local.Parameters("posy").Value = 6
' a shape key, applied by a clip with an animated weight
Application.StoreShapeKey vkSoft.FullName & ".pnt[*]", "Puff", 1
vkShaped = False
For Each vkCluster In vkSoft.ActivePrimitive.Geometry.Clusters
    For Each vkKey In vkCluster.LocalProperties
        If vkKey.Name = "Puff" Then
            vkV = vkKey.Elements.Array
            vkV(0, 0) = -3
            vkKey.Elements.Array = vkV
            Set vkClip = Application.ApplyShapeKey(vkKey.FullName, , , 1, 11)
            Application.Dictionary.GetObject(vkClip.FullName & ".actionclip.weight").AddFCurve2 Array(1, 0, 11, 1)
            vkShaped = True
        End If
    Next
Next
Err.Clear

Application.Instantiate "chair"
Set vkOne = vkRoot.FindChild("chair_Instance")
vkOne.Name = "one"
vkOne.Kinematics.Local.Parameters("posx").Value = 8
vkOne.Kinematics.Local.Parameters("roty").Value = 40
vkOne.Kinematics.Local.Parameters("sclx").Value = 2
Application.SaveKey "one.kine.local.posz", 1, 0
Application.SaveKey "one.kine.local.posz", 11, 5
Set vkOwn = vkOne.AddNull("ownChild")
Expect vkOne.ModelKind = 2 And vkOne.Kinematics.Local.Parameters("posz").IsAnimated, "a model and a keyed instance of it"

Set vkHolder = vkRoot.AddNull("holder")
vkHolder.Kinematics.Local.Parameters("posy").Value = 10
Application.Instantiate "chair"
Set vkTwo = vkRoot.FindChild("chair_Instance")
vkHolder.AddChild vkTwo
vkTwo.Name = "two"
vkTwo.Kinematics.Local.Parameters("posz").Value = -4

' a model holding an instance, itself instanced
Set vkSet = vkRoot.AddModel(, "set")
Application.Instantiate "chair"
Set vkInner = vkRoot.FindChild("chair_Instance")
vkSet.AddChild vkInner
vkInner.Name = "inSet"
vkInner.Kinematics.Local.Parameters("posx").Value = -6
Application.Instantiate "set"
Set vkSet2 = vkRoot.FindChild("set_Instance")
vkSet2.Name = "set2"
vkSet2.Kinematics.Local.Parameters("posz").Value = 12
Err.Clear

Application.SetValue "PlayControl.Current", 11
vkAt11 = vkSoft.ActivePrimitive.Geometry.Points(0).Position.X
Application.SetValue "PlayControl.Current", 1
Expect vkShaped And Abs(vkAt11 - vkSoft.ActivePrimitive.Geometry.Points(0).Position.X) > 1, "a moving shape key in the model"
vkBefore = Picture()
vkInstancesBefore = Count("#model")
vkMeshesBefore = Count("polymsh")
vkR = Application.XsiFbxExport("@FILE@", False, False, False, True)
Expect vkR, "export of the whole scene"

Application.NewScene , False
Err.Clear
vkN = Application.XsiFbxImport("@FILE@", True, False, True, True)
Expect vkN > 0, "import (" & vkN & " nodes)"
Expect Count("#model") = vkInstancesBefore And Count("polymsh") = vkMeshesBefore, "as many models (" & Count("#model") & " of " & vkInstancesBefore & ") and meshes (" & Count("polymsh") & " of " & vkMeshesBefore & ")"
Differ vkBefore, Picture(), "the same objects, instances and places at frames 1, 6 and 11"

' instances switched off: the copies become objects of their own
Application.NewScene , False
Err.Clear
vkN = Application.XsiFbxImport("@FILE@", True, False, True, False)
Set vkRoot = Application.ActiveProject.ActiveScene.Root
vkKinds = 0
For Each vkO In vkRoot.FindChildren("*", "#model", "", True)
    If vkO.ModelKind = 2 Then vkKinds = vkKinds + 1
Next
Expect vkKinds = 0 And Count("polymsh") = 10, "with instances off: no instances, a mesh for every copy (" & Count("polymsh") & ")"

' a shared mesh without its model: two instances exported on their own become one mesh and an instance of it
Application.NewScene , False
Err.Clear
Set vkRoot = Application.ActiveProject.ActiveScene.Root
Set vkM = vkRoot.AddModel(, "lamp")
Set vkShade = vkM.AddGeometry("Cone", "MeshSurface")
vkShade.Name = "shade"
Application.Instantiate "lamp"
Set vkA = vkRoot.FindChild("lamp_Instance") : vkA.Name = "left"
vkA.Kinematics.Local.Parameters("posx").Value = -5
Application.Instantiate "lamp"
Set vkB = vkRoot.FindChild("lamp_Instance") : vkB.Name = "right"
vkB.Kinematics.Local.Parameters("posx").Value = 5
Application.SelectObj "left,right", , True
Err.Clear
vkR = Application.XsiFbxExport("@FILE@", True, False, False, False)
Expect vkR, "export of two instances without their model"
Application.NewScene , False
Err.Clear
vkN = Application.XsiFbxImport("@FILE@", True, False, False, True)
Set vkRoot = Application.ActiveProject.ActiveScene.Root
vkKinds = 0 : vkWhere = ""
For Each vkO In vkRoot.FindChildren("*", "#model", "", True)
    If vkO.ModelKind = 2 Then vkKinds = vkKinds + 1
Next
Expect Count("polymsh") = 1 And vkKinds = 1, "one mesh and one instance of it (" & Count("polymsh") & ", " & vkKinds & ")"
Set vkLeft = vkRoot.FindChild("left") : Set vkRight = vkRoot.FindChild("right")
Say "     left: " & vkLeft.Type & ", right: " & vkRight.Type
Err.Clear

' the whole scene copied through the exchange form
Application.SelectObj "left,right", , True
Err.Clear
vkD = Application.XsiFbxCopy("@DIR@\copy.fbx")
Expect vkD = 0, "a copy of the imported instances through a file: " & vkD & " differences"
