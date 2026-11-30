' Cameras, lights and animation through a file and back. Besides the add-on's own comparison, every object's place and
' facing in the world are compared at several frames through Softimage's object model.
Sub Expect(vkOk, vkWhat)
    If Err.Number <> 0 Then Say "FAIL " & vkWhat & ": " & Err.Description : Err.Clear : Exit Sub
    If vkOk Then Say "ok   " & vkWhat Else Say "FAIL " & vkWhat
End Sub
Function Near(vkA, vkB)
    Near = Abs(vkA - vkB) < 0.001
End Function
' where an object is at a frame, and where its -Z and Y axes point
Function Pose(vkObject, vkFrame)
    Application.SetValue "PlayControl.Current", vkFrame   ' (asking for a frame directly can give stale values)
    Set t = vkObject.Kinematics.Global.Transform
    vkCarried = (Left(vkObject.Name, 4) = "held")
    ' Softimage keeps a stale world transform for the script-made child here: it is composed from the parent's instead
    If vkCarried Then Set t = vkObject.Parent.Kinematics.Global.Transform
    Pose = ""
    For Each v In Array(Array(0, 0, 0), Array(0, 0, -1), Array(0, 1, 0))
        Set w = XSIMath.CreateVector3(v(0), v(1), v(2))
        If vkCarried Then Set w = XSIMath.MapObjectPositionToWorldSpace(vkObject.Kinematics.Local.Transform, w)
        Set w = XSIMath.MapObjectPositionToWorldSpace(t, w)
        Pose = Pose & Round(w.X, 2) & " " & Round(w.Y, 2) & " " & Round(w.Z, 2) & "; "
    Next
End Function
Sub Curve(vkParameter, vkKeys)
    vkParameter.AddFCurve2 vkKeys
End Sub

On Error Resume Next
Set vkRoot = Application.ActiveProject.ActiveScene.Root
Application.SetValue "PlayControl.Rate", 25
Application.SetValue "PlayControl.Out", 20
Application.SetValue "PlayControl.In", 1
Err.Clear

Set vkTop = vkRoot.AddNull("rig")
Set vkMover = vkTop.AddNull("mover")
vkMover.rotorder = 2
vkMover.Kinematics.Local.Parameters("rotorder").Value = 2
Curve vkMover.posx, Array(1, 0, 10, 5, 20, -3)
Curve vkMover.roty, Array(1, 0, 20, 540)
Curve vkMover.sclz, Array(1, 1, 20, 2)
vkMover.rotx.Value = 25
Expect True, "an animated null"

Set vkCamera = vkTop.AddPrimitive("Camera", "shot")
vkCamera.posx.Value = 1 : vkCamera.posy.Value = 2 : vkCamera.posz.Value = 8 : vkCamera.rotx.Value = -10 : vkCamera.roty.Value = 15
Application.SetValue vkCamera.FullName & ".camera.fovtype", 1
Curve vkCamera.ActivePrimitive.Parameters("fov"), Array(1, 40, 20, 70)
Application.SetValue vkCamera.FullName & ".camera.near", 0.5
Curve vkCamera.posz, Array(1, 8, 20, 4)
Expect True, "a camera with an animated lens"

' the new scene's camera looks at its interest through a constraint
Set vkAimed = vkRoot.FindChild("Camera_Root").FindChild("Camera")
Set vkAim = vkRoot.FindChild("Camera_Root").FindChild("Camera_Interest")
Curve vkAim.posx, Array(1, -8, 20, 8)
Expect vkAimed.Kinematics.Constraints.Count > 0, "an aimed camera"

Set vkSpot = vkTop.AddLight("Spot", False, "spot")
vkSpot.posy.Value = 5 : vkSpot.rotx.Value = -75
Application.SetValue vkSpot.FullName & ".light.LightCone", 35
Set vkShader = vkSpot.Shaders(0)
vkShader.Parameters("color").Parameters("red").Value = 0.9
vkShader.Parameters("color").Parameters("green").Value = 0.4
vkShader.Parameters("color").Parameters("blue").Value = 0.2
Curve vkShader.Parameters("intensity"), Array(1, 0.2, 20, 1.5)
Set vkSun = vkTop.AddLight("Infinite", False, "sun")
vkSun.roty.Value = 40 : vkSun.rotx.Value = -30
Set vkSoft = vkTop.AddLight("Point", False, "soft")
Application.SetValue vkSoft.FullName & ".light.LightArea", True
Curve vkSoft.posy, Array(1, 0, 20, 4)
Expect True, "three lights"
Set vkUnder = vkCamera.AddNull("held")
vkUnder.posz.Value = -3 : vkUnder.posy.Value = 0.5 : vkUnder.roty.Value = 20
Expect True, "an object carried by the camera"

Set vkNames = CreateObject("Scripting.Dictionary")
Application.SelectObj vkTop.FullName & ",Camera_Root", "BRANCH"
vkDiff = -2 : Err.Clear
vkDiff = Application.XsiFbxCopy("@FILE@")
Expect vkDiff = 0, "no difference after the file (" & vkDiff & ")"

Dim vkTop2, vkRoot2
For Each vkChild In vkRoot.Children
    If vkChild.Name <> "rig" And Left(vkChild.Name, 3) = "rig" Then Set vkTop2 = vkChild
    If vkChild.Name <> "Camera_Root" And Left(vkChild.Name, 11) = "Camera_Root" Then Set vkRoot2 = vkChild
Next
Function Child(vkParent, vkName)
    For Each vkC In vkParent.Children
        If Left(vkC.Name, Len(vkName)) = vkName Then Set Child = vkC : Exit Function
    Next
End Function
Sub Compare(vkA, vkB, vkWhat)
    vkBad = ""
    For Each f In Array(1, 7, 13, 20)
        If Pose(vkA, f) <> Pose(vkB, f) Then vkBad = vkBad & " frame " & f & ": " & Pose(vkA, f) & " / " & Pose(vkB, f)
    Next
    Expect vkBad = "", vkWhat & " is where it was, facing the same way, at four frames" & vkBad
End Sub
Compare vkMover, Child(vkTop2, "mover"), "the null"
Compare vkCamera, Child(vkTop2, "shot"), "the camera"
Compare vkAimed, Child(vkRoot2, "Camera"), "the aimed camera"
Compare vkSpot, Child(vkTop2, "spot"), "the spot"
Compare vkSun, Child(vkTop2, "sun"), "the sun"
Compare vkSoft, Child(vkTop2, "soft"), "the area light"
Compare vkUnder, Child(Child(vkTop2, "shot"), "held"), "the carried object"
Set vkCamera2 = Child(vkTop2, "shot")
Expect vkCamera2.Type = "camera" And Near(vkCamera2.ActivePrimitive.Parameters("fov").Value(10), vkCamera.ActivePrimitive.Parameters("fov").Value(10)), "the lens at frame 10"
Set vkSpot2 = Child(vkTop2, "spot")
Expect Near(vkSpot2.ActivePrimitive.Parameters("LightCone").Value, 35) And Near(vkSpot2.Shaders(0).Parameters("color").Parameters("green").Value, 0.4), "the spot's cone and colour"
Expect Near(vkSpot2.Shaders(0).Parameters("intensity").Value(10), vkShader.Parameters("intensity").Value(10)), "the spot's strength at frame 10"
Expect Child(vkTop2, "soft").ActivePrimitive.Parameters("LightArea").Value = True, "the area light stays one"

' into a new scene: the timeline comes from the file
Application.NewScene , False
Err.Clear
vkCount = Application.XsiFbxImport("@FILE@")
Expect vkCount > 5, "imported into a new scene (" & vkCount & ")"
Expect Application.GetValue("PlayControl.Rate") = 25 And Application.GetValue("PlayControl.In") = 1 And Application.GetValue("PlayControl.Out") = 20, "the timeline: " & Application.GetValue("PlayControl.In") & " to " & Application.GetValue("PlayControl.Out") & " at " & Application.GetValue("PlayControl.Rate")
