' Meshes with known content are copied through the exchange form (XsiFbxCopy). Besides the add-on's own comparison,
' the copies are checked here through Softimage's object model, so that reading and writing cannot agree on a mistake.
Sub Expect(vkOk, vkWhat)
    If Err.Number <> 0 Then Say "FAIL " & vkWhat & ": " & Err.Description : Err.Clear : Exit Sub
    If vkOk Then Say "ok   " & vkWhat Else Say "FAIL " & vkWhat
End Sub

' the hard edges of a mesh as "a-b," pairs of point numbers
Function HardEdges(vkObject)
    HardEdges = ""
    For Each vkEdge In vkObject.ActivePrimitive.Geometry.Edges
        If vkEdge.IsHard Then
            vkA = vkEdge.Points(0).Index : vkB = vkEdge.Points(1).Index
            If vkA > vkB Then vkT = vkA : vkA = vkB : vkB = vkT
            HardEdges = HardEdges & vkA & "-" & vkB & ","
        End If
    Next
End Function

' every polygon's corners with their points and normals, as text
Function Corners(vkObject)
    Dim i, vkX, vkY, vkZ
    Set vkMesh = vkObject.ActivePrimitive.Geometry
    Corners = ""
    For Each vkPolygon In vkMesh.Polygons
        For i = 0 To vkPolygon.Nodes.Count - 1
            Set vkNode = vkPolygon.Nodes(i)
            vkNode.Normal.Get vkX, vkY, vkZ
            Corners = Corners & vkPolygon.Points(i).Index & " n" & Round(vkX, 3) & "/" & Round(vkY, 3) & "/" & Round(vkZ, 3) & ";"
        Next
    Next
End Function

' the values of the UV or colour set in use, corner by corner in polygon order
Function Values(vkObject, vkProperty)
    Dim i, k, n, vkData
    vkData = vkProperty.Elements.Array
    Values = ""
    For Each vkPolygon In vkObject.ActivePrimitive.Geometry.Polygons
        For i = 0 To vkPolygon.Nodes.Count - 1
            n = vkPolygon.Nodes(i).Index
            For k = 0 To UBound(vkData, 1)
                Values = Values & Round(vkData(k, n), 3) & " "
            Next
            Values = Values & ";"
        Next
    Next
End Function

Function UvSet(vkObject)
    For Each vkCluster In vkObject.ActivePrimitive.Geometry.Clusters
        For Each vkProperty In vkCluster.LocalProperties
            If vkProperty.Type = "uvspace" Then Set UvSet = vkProperty
        Next
    Next
End Function

Function Creases(vkObject)
    Creases = ""
    For Each vkEdge In vkObject.ActivePrimitive.Geometry.Edges
        If vkEdge.Crease <> 0 Then Creases = Creases & vkEdge.Points(0).Index & "-" & vkEdge.Points(1).Index & "=" & Round(vkEdge.Crease, 3) & ","
    Next
End Function

On Error Resume Next
Set vkRoot = Application.ActiveProject.ActiveScene.Root

' a hierarchy: a null, under it a cube with UVs and some hard edges, under that a grid with a pentagon
Set vkTop = vkRoot.AddNull("top")
vkTop.posx.Value = 1.5 : vkTop.roty.Value = 30 : vkTop.sclz.Value = 2
Set vkCube = vkTop.AddGeometry("Cube", "MeshSurface", "box")
vkCube.posy.Value = 2 : vkCube.rotx.Value = 15 : vkCube.Kinematics.Local.Parameters("rotorder").Value = 4
Application.CreateProjection vkCube
Expect True, "UVs made"
Application.CreateVertexColorSupport , "Paint", vkCube
Expect True, "a colour set made"
Set vkPaint = vkCube.ActivePrimitive.Geometry.CurrentVertexColor
vkArray = vkPaint.Elements.Array
For i = 0 To UBound(vkArray, 2)
    vkArray(0, i) = (i Mod 4) * 0.25 : vkArray(1, i) = (i Mod 3) * 0.5 : vkArray(2, i) = 0.125 : vkArray(3, i) = 1
Next
vkPaint.Elements.Array = vkArray
Expect True, "colours painted"
Application.ApplyOp "MarkHardEdgeVertex", vkCube.FullName & ".edge[1,4,9]"
Expect True, "edges marked hard"

Dim vkPoints(2, 4)
vkFiveX = Array(0, 1, 1.5, 0.5, -0.5) : vkFiveZ = Array(0, 0, -1, -1.5, -1)
For i = 0 To 4
    vkPoints(0, i) = vkFiveX(i) : vkPoints(1, i) = 0 : vkPoints(2, i) = vkFiveZ(i)
Next
Err.Clear
Set vkFive = vkCube.AddPolygonMesh(vkPoints, Array(5, 0, 1, 2, 3, 4), "five")
vkFive.posz.Value = -3
Expect vkFive.ActivePrimitive.Geometry.Polygons.Count = 1, "a five sided polygon made for the test"

Expect HardEdges(vkCube) <> "", "the original has hard edges: " & HardEdges(vkCube)
Expect Creases(vkCube) <> "", "the original has a crease: " & Creases(vkCube)

' once without a file and once through an FBX file
vkFile = "@FILE@"
For vkPass = 1 To 2
    vkVia = "" : If vkPass = 2 Then vkVia = vkFile : Say "---- through the file"
    Set vkBefore = CreateObject("Scripting.Dictionary")
    For Each vkChild In vkRoot.Children
        vkBefore(vkChild.Name) = True
    Next
    Application.SelectObj vkTop.FullName, "BRANCH"
    vkDiff = -2
    Err.Clear
    vkDiff = Application.XsiFbxCopy(vkVia)
    Expect vkDiff = 0, "the add-on's own comparison finds no difference (" & vkDiff & ")"
    Set vkTop2 = Nothing
    For Each vkChild In vkRoot.Children
        If Not vkBefore.Exists(vkChild.Name) Then Set vkTop2 = vkChild
    Next
    Check2 vkTop2, vkCube, vkFive
Next

Sub Check2(vkTop2, vkCube, vkFive)
    On Error Resume Next
    Err.Clear
    Expect Not vkTop2 Is Nothing, "the copied hierarchy exists"
    Expect Abs(vkTop2.posx.Value - 1.5) < 0.0001 And Abs(vkTop2.roty.Value - 30) < 0.001 And Abs(vkTop2.sclz.Value - 2) < 0.0001, "the null's transform"
    Set vkCube2 = vkTop2.Children(0)
    Expect vkCube2.Kinematics.Local.Parameters("rotorder").Value = 4 And Abs(vkCube2.rotx.Value - 15) < 0.001, "the cube's rotation order and rotation"
    Expect Abs(vkCube2.Kinematics.Global.Transform.PosY - vkCube.Kinematics.Global.Transform.PosY) < 0.0001, "the cube's place in the world"
    Expect vkCube2.ActivePrimitive.Geometry.Points.Count = vkCube.ActivePrimitive.Geometry.Points.Count And vkCube2.ActivePrimitive.Geometry.Polygons.Count = vkCube.ActivePrimitive.Geometry.Polygons.Count, "the cube's points and polygons"
    Expect HardEdges(vkCube) = HardEdges(vkCube2), "the same edges are hard: " & HardEdges(vkCube2)
    Expect Creases(vkCube) = Creases(vkCube2), "the same creases: " & Creases(vkCube2)
    Expect Corners(vkCube) = Corners(vkCube2), "every polygon corner has the same point and normal"
    vkA = Values(vkCube, UvSet(vkCube)) : vkB = Values(vkCube2, UvSet(vkCube2))
    Expect Len(vkA) > 20 And vkA = vkB, "the same UVs"
    vkA = Values(vkCube, vkCube.ActivePrimitive.Geometry.CurrentVertexColor) : vkB = Values(vkCube2, vkCube2.ActivePrimitive.Geometry.CurrentVertexColor)
    Expect Len(vkA) > 20 And vkA = vkB, "the same colours"
    Set vkFive2 = vkCube2.Children(0)
    Expect vkFive2.ActivePrimitive.Geometry.Polygons(0).Points.Count = 5, "the five sided polygon stays one polygon"
    Expect Corners(vkFive) = Corners(vkFive2), "its corners"
End Sub
