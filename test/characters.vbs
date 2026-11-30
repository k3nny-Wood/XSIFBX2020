' Characters through a file and back: envelopes on nulls and on a chain, shape keys, a neutral pose. Besides the add-on's
' own comparison, the deformed points of original and copy are compared in the world at several frames.
Sub Expect(vkOk, vkWhat)
    If Err.Number <> 0 Then Say "FAIL " & vkWhat & ": " & Err.Description : Err.Clear : Exit Sub
    If vkOk Then Say "ok   " & vkWhat Else Say "FAIL " & vkWhat
End Sub
Function Points(vkObject)
    Dim i, vkT, vkData, vkW
    On Error Resume Next
    Set vkT = vkObject.Kinematics.Global.Transform
    vkData = vkObject.ActivePrimitive.Geometry.Points.PositionArray
    Dim vkWorldPoints()
    ReDim vkWorldPoints(2, UBound(vkData, 2))
    For i = 0 To UBound(vkData, 2)
        Set vkW = XSIMath.MapObjectPositionToWorldSpace(vkT, XSIMath.CreateVector3(vkData(0, i), vkData(1, i), vkData(2, i)))
        vkWorldPoints(0, i) = vkW.X : vkWorldPoints(1, i) = vkW.Y : vkWorldPoints(2, i) = vkW.Z
    Next
    Points = vkWorldPoints
    If Err.Number <> 0 Then Say "     points of " & vkObject.Name & ": " & Err.Description
End Function
Sub Compare(vkA, vkB, vkWhat)
    Dim f, i, k
    On Error Resume Next
    vkWorst = 0 : vkMoved = 0
    For Each f In Array(1, 6, 11, 16)
        Application.SetValue "PlayControl.Current", f
        vkP = Points(vkA) : vkQ = Points(vkB)
        If f = 1 Then vkStart = vkP
        If UBound(vkP, 2) <> UBound(vkQ, 2) Then vkWorst = 1000
        If Err.Number <> 0 Then Say "     compare " & vkWhat & ": " & Err.Description : Err.Clear : vkWorst = 1000
        For i = 0 To UBound(vkP, 2)
            For k = 0 To 2
                If Abs(vkP(k, i) - vkQ(k, i)) > vkWorst Then vkWorst = Abs(vkP(k, i) - vkQ(k, i))
                If Abs(vkP(k, i) - vkStart(k, i)) > vkMoved Then vkMoved = Abs(vkP(k, i) - vkStart(k, i))
            Next
        Next
    Next
    Expect vkWorst < 0.002 And vkMoved > 0.1, vkWhat & ": the same points in the world at four frames (largest difference " & Round(vkWorst, 4) & ", movement " & Round(vkMoved, 2) & ")"
End Sub
Function Child(vkParent, vkName)
    For Each vkC In vkParent.Children
        If Left(vkC.Name, Len(vkName)) = vkName Then Set Child = vkC : Exit Function
    Next
End Function

On Error Resume Next
Set vkRoot = Application.ActiveProject.ActiveScene.Root
Application.SetValue "PlayControl.Out", 16
Application.SetValue "PlayControl.In", 1
Err.Clear
Set vkTop = vkRoot.AddNull("character")
vkTop.posx.Value = 2

' a skin on two nulls
Set vkA = vkTop.AddNull("hip")
Set vkB = vkA.AddNull("knee") : vkB.posy.Value = 4
Set vkSkin = vkTop.AddGeometry("Cylinder", "MeshSurface", "skin") : vkSkin.posy.Value = 4
Application.SetValue vkSkin.FullName & ".cylinder.height", 8
Application.SetValue vkSkin.FullName & ".polymsh.geom.subdivv", 8
Application.ApplyFlexEnv vkSkin.FullName & ";" & vkA.FullName & "," & vkB.FullName, False
Expect vkSkin.Envelopes.Count = 1, "a skinned cylinder"
vkB.rotz.AddFCurve2 Array(1, 0, 16, 70)
vkA.rotx.AddFCurve2 Array(1, 0, 16, 30)

' a skin on a chain moved by its effector
Set vkChain = vkRoot.Add3DChain(Array(8, 0, 0), Array(8, 3, 0.4), Array(0, 0, 1), "limb")
vkChain.AddBone Array(8, 6, 0)
If Err.Number <> 0 Then Say "     chain: " & Err.Description : Err.Clear
Application.ParentObj vkTop.FullName, vkChain.FullName
Set vkTube = vkTop.AddGeometry("Cylinder", "MeshSurface", "tube") : vkTube.posx.Value = 6 : vkTube.posy.Value = 3
Application.SetValue vkTube.FullName & ".cylinder.height", 6
Application.SetValue vkTube.FullName & ".cylinder.radius", 0.5
Application.SetValue vkTube.FullName & ".polymsh.geom.subdivv", 8
Application.ApplyFlexEnv vkTube.FullName & ";" & vkChain.Bones(0).FullName & "," & vkChain.Bones(1).FullName, False
If Err.Number <> 0 Then Say "     tube: " & Err.Description : Err.Clear
Say "     chain " & TypeName(vkChain) & " " & vkChain.FullName & " bones " & vkChain.Bones.Count
If Err.Number <> 0 Then Say "     chain: " & Err.Description : Err.Clear
Expect vkTube.Envelopes.Count = 1, "a skin on a chain"
vkChain.Effector.posx.AddFCurve2 Array(1, vkChain.Effector.posx.Value, 16, vkChain.Effector.posx.Value + 3)
Expect True, "the effector animated"

' shape keys with animated and fixed weights
Set vkFace = vkTop.AddGeometry("Cube", "MeshSurface", "face") : vkFace.posx.Value = -10
Application.StoreShapeKey vkFace.FullName & ".pnt[*]", "Up", 1
Application.StoreShapeKey vkFace.FullName & ".pnt[*]", "Out", 1
Sub Offset(vkName, vkPoint, vkX, vkY)
    For Each vkCluster In vkFace.ActivePrimitive.Geometry.Clusters
        For Each vkKey In vkCluster.LocalProperties
            If vkKey.Name = vkName Then
                vkV = vkKey.Elements.Array
                vkV(0, vkPoint) = vkX : vkV(1, vkPoint) = vkY
                vkKey.Elements.Array = vkV
                Set vkClip = Application.ApplyShapeKey(vkKey.FullName, , , 1, 16)
                Set vkClips(vkName) = vkClip
            End If
        Next
    Next
End Sub
Set vkClips = CreateObject("Scripting.Dictionary")
Offset "Up", 6, 0, 3
Offset "Out", 5, 2, 0
Set vkW1 = Application.Dictionary.GetObject(vkClips("Up").FullName & ".actionclip.weight")
vkW1.AddFCurve2 Array(1, 0, 16, 1)
Set vkW2 = Application.Dictionary.GetObject(vkClips("Out").FullName & ".actionclip.weight")
vkW2.Value = 0.5
Expect True, "two shape keys"
Application.SetValue "PlayControl.Current", 16
vkP = vkFace.ActivePrimitive.Geometry.Points(6).Position.Y
vkQ = vkFace.ActivePrimitive.Geometry.Points(5).Position.X
Say "     at frame 16 point 6 height " & vkP & ", point 5 across " & vkQ
Application.SetValue "PlayControl.Current", 1

' a neutral pose
Set vkNeutral = vkTop.AddNull("posed") : vkNeutral.posz.Value = 3 : vkNeutral.roty.Value = 40
Application.SetNeutralPose vkNeutral
vkNeutral.posx.Value = 1 : vkNeutral.rotx.Value = 20
Expect True, "a null with a neutral pose"

Application.SelectObj vkTop.FullName, "BRANCH"
vkDiff = -2 : Err.Clear
vkDiff = Application.XsiFbxCopy("@FILE@")
Expect vkDiff = 0, "no difference after the file (" & vkDiff & ")"
For Each vkC In vkRoot.Children
    If vkC.Name <> "character" And Left(vkC.Name, 9) = "character" Then Set vkCopy = vkC
Next
Say "     copy " & vkCopy.Name & " " & vkCopy.Children.Count & " " & Err.Description
Err.Clear
Compare vkSkin, Child(vkCopy, "skin"), "the skin on nulls"
If Err.Number <> 0 Then Say "FAIL compare: " & Err.Description : Err.Clear
Expect Child(vkCopy, "skin").Envelopes.Count = 1, "the copy has an envelope"
Compare vkTube, Child(vkCopy, "tube"), "the skin on the chain"
Compare vkFace, Child(vkCopy, "face"), "the shaped mesh"
Application.SetValue "PlayControl.Current", 16
Set vkFace2 = Child(vkCopy, "face")
Expect Abs(vkFace2.ActivePrimitive.Geometry.Points(6).Position.Y - 7) < 0.001 And Abs(vkFace2.ActivePrimitive.Geometry.Points(5).Position.X - 6) < 0.001, "the copy's shapes at their weights at frame 16"
Application.SetValue "PlayControl.Current", 1
Set vkT1 = vkNeutral.Kinematics.Global.Transform : Set vkT2 = Child(vkCopy, "posed").Kinematics.Global.Transform
Expect Abs(vkT1.PosX - vkT2.PosX) < 0.001 And Abs(vkT1.PosZ - vkT2.PosZ) < 0.001, "the neutral posed null stands where it did"
