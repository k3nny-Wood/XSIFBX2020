' Materials through a file and back: two Cycles materials with pictures on one mesh (the second on a polygon cluster),
' one without pictures on another, and a plain Phong material.
Sub Expect(vkOk, vkWhat)
    If Err.Number <> 0 Then Say "FAIL " & vkWhat & ": " & Err.Description : Err.Clear : Exit Sub
    If vkOk Then Say "ok   " & vkWhat Else Say "FAIL " & vkWhat
End Sub
Dim vkPath
Function Node(vkKind, vkName)
    Set Node = Application.CreateShaderFromProgID("CyclesShadersPlugin.Cycles" & vkKind & ".1.0", vkPath, vkName)
End Function
Sub Wire(a, b)
    Application.SIConnectShaderToCnxPoint a, b, False
End Sub
Function Picture(vkName)
    Set vkImage = Node("ImageTexture", "img_" & vkName)
    Set vkClip = Application.SICreateImageClip2("@DIR@\" & vkName & ".png")
    Wire vkClip(0).FullName, vkImage.FullName & ".image"
    Set Picture = vkImage
End Function
Function Cycles(vkName)
    Set vkMaterial = Application.ActiveProject.ActiveScene.ActiveMaterialLibrary.CreateMaterial("Phong", vkName)
    vkPath = vkMaterial.FullName
    vkOld = vkMaterial.Shaders(0).FullName
    Set vkSurface = Node("PrincipledBSDF", "cycPrincipledBSDF")
    Wire vkSurface.FullName & ".outBSDF", vkPath & ".surface"
    Application.DisconnectAndDeleteOrUnnestShaders vkOld, vkPath
    Set Cycles = vkSurface
End Function

' every material of an object with the pictures it reaches, as text
Function Used(vkObject)
    Used = ""
    For Each vkMaterial In vkObject.Materials
        Used = Used & "[" & vkMaterial.Name
        For Each vkShader In vkMaterial.GetAllShaders
            For Each vkParameter In vkShader.Parameters
                If vkParameter.ScriptName = "image" Or vkParameter.ScriptName = "tex" Then
                    If Not vkParameter.Source Is Nothing Then Used = Used & " " & LCase(vkParameter.Source.Source.Parameters("FileName").Value)
                    Err.Clear
                End If
            Next
        Next
        Used = Used & "]"
    Next
End Function

On Error Resume Next
Set vkRoot = Application.ActiveProject.ActiveScene.Root
Set vkTop = vkRoot.AddNull("top")
Set vkCube = vkTop.AddGeometry("Cube", "MeshSurface", "box")
Set vkBall = vkTop.AddGeometry("Sphere", "MeshSurface", "ball")

Set s = Cycles("Mapped") : vkFirst = vkPath
Set vkMix = Node("MixColor", "mix") : Application.SetValue vkMix.FullName & ".Type", "Multiply"
Wire Picture("albedo").FullName & ".outColor", vkMix.FullName & ".A"
Wire Picture("ao").FullName & ".outColor", vkMix.FullName & ".B"
Wire vkMix.FullName & ".outResult", s.FullName & ".BaseColor"
Wire Picture("rough").FullName & ".outColor", s.FullName & ".Roughness"
Wire Picture("metal").FullName & ".outColor", s.FullName & ".Metallic"
Wire Picture("opacity").FullName & ".outColor", s.FullName & ".Alpha"
Set vkNormal = Node("NormalMap", "nmap")
Wire Picture("normal").FullName & ".outColor", vkNormal.FullName & ".Color"
Wire vkNormal.FullName & ".outNormal", s.FullName & ".Normal"
Set vkHeight = Node("Displacement", "disp")
Wire Picture("height").FullName & ".outColor", vkHeight.FullName & ".Height"
Wire vkHeight.FullName & ".outDisplacement", vkFirst & ".displacement"
Expect True, "a material with seven pictures"

Set s = Cycles("Second") : vkSecond = vkPath
Application.SetValue s.FullName & ".Roughness", 0.2
Application.SetValue s.FullName & ".Metallic", 0.75
Application.SetValue s.FullName & ".IOR", 1.7
Application.SetValue s.FullName & ".EmissionColor.red", 0.5
Application.SetValue s.FullName & ".EmissionStrength", 4
Set vkInvert = Node("Invert", "inv")
Wire Picture("gloss").FullName & ".outColor", vkInvert.FullName & ".Color"
Wire vkInvert.FullName & ".outColor", s.FullName & ".Roughness"
Wire Picture("glow").FullName & ".outColor", s.FullName & ".EmissionColor"
Set s = Cycles("Flat") : vkThird = vkPath
Application.SetValue s.FullName & ".BaseColor.red", 0.1
Application.SetValue s.FullName & ".BaseColor.green", 0.6
Application.SetValue s.FullName & ".BaseColor.blue", 0.3
Application.SetValue s.FullName & ".Alpha", 0.5
Application.SetValue s.FullName & ".TransmissionWeight", 0.25

Application.AssignMaterial vkFirst & "," & vkCube.FullName
Application.CreateClusterWithName vkCube.FullName & ".poly[1,3]", "two"
If Err.Number <> 0 Then Err.Clear
Set vkCluster = vkCube.ActivePrimitive.Geometry.AddCluster("poly", "two", Array(1, 3))
Application.AssignMaterial vkSecond & "," & vkCluster.FullName
Application.AssignMaterial vkThird & "," & vkBall.FullName
Expect True, "assigned: " & Used(vkCube) & " " & Used(vkBall)

Application.SelectObj vkTop.FullName, "BRANCH"
vkDiff = -2 : Err.Clear
vkDiff = Application.XsiFbxCopy("@FILE@")
Expect vkDiff = 0, "no difference after the file (" & vkDiff & ")"
Set vkCopy = Nothing
For Each vkChild In vkRoot.Children
    If vkChild.Name <> "top" And Left(vkChild.Name, 3) = "top" Then Set vkCopy = vkChild
Next
Set vkCube2 = Nothing : Set vkBall2 = Nothing
For Each vkChild In vkCopy.Children
    If Left(vkChild.Name, 3) = "box" Then Set vkCube2 = vkChild
    If Left(vkChild.Name, 4) = "ball" Then Set vkBall2 = vkChild
Next
Say "     copy: " & Used(vkCube2) & " " & Used(vkBall2)
vkA = Used(vkCube2)
Expect InStr(vkA, "albedo.png") > 0 And InStr(vkA, "normal.png") > 0 And InStr(vkA, "height.png") > 0 And InStr(vkA, "gloss.png") > 0, "the copy's pictures"
Expect vkCube2.ActivePrimitive.Geometry.Clusters.Count > 0, "the copy has its polygon cluster"

' a Phong material comes through as colour and transparency
Set vkPlain = vkRoot.AddGeometry("Cube", "MeshSurface", "plain")
vkPlain.AddMaterial "Phong", False, "Old"
Application.SetValue vkPlain.Material.FullName & ".Phong.diffuse.red", 0.9
Application.SetValue vkPlain.Material.FullName & ".Phong.diffuse.green", 0.2
Application.SelectObj "plain"
vkFile = Replace("@FILE@", ".fbx", "_plain.fbx")
vkDone = Application.XsiFbxExport(vkFile)
vkBefore = vkRoot.Children.Count
vkCount = Application.XsiFbxImport(vkFile)
Set vkBack = Nothing
For Each vkChild In vkRoot.Children
    If vkChild.Name <> "plain" And Left(vkChild.Name, 5) = "plain" Then Set vkBack = vkChild
Next
vkRed = -1
For Each vkShader In vkBack.Material.GetAllShaders
    If InStr(vkShader.ProgID, "PrincipledBSDF") > 0 Then vkRed = vkShader.Parameters("BaseColor").Parameters("red").Value
Next
Expect Abs(vkRed - 0.9) < 0.001, "the Phong colour arrives in a Cycles material (" & vkRed & ")"
