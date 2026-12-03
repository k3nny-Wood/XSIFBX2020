@echo off
setlocal
cd /d "%~dp0"
rem Builds the Softimage add-on in workgroup\Addons\XsiFbx.
rem XSISDK_ROOT may point at another Softimage SDK; the default is Softimage 2015 SP2.
rem FBXSDK_ROOT: Autodesk's FBX SDK, installed separately.
if not defined XSISDK_ROOT set "XSISDK_ROOT=C:\Program Files\Autodesk\Softimage 2015 SP2\XSISDK"
if not defined FBXSDK_ROOT set "FBXSDK_ROOT=C:\Program Files\Autodesk\FBX\FBX SDK\2020.3.11"
rem The FBX SDK 2020.3.11 libraries need a newer compiler (14.44) than some Visual Studio installs default to.
if not defined VCVARS_VER set "VCVARS_VER=14.44"
if not defined VCVARS set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
call "%VCVARS%" -vcvars_ver=%VCVARS_VER% >nul
if not exist build\plugin mkdir build\plugin
if not defined PLUGDIR set "PLUGDIR=workgroup\Addons\XsiFbx\Application\Plugins"
rem (a package builds the Microsoft runtime into the add-on: CRT=/MT, with the SDK's -mt libraries)
if not defined CRT set "CRT=/MD"
set "CRTSUF=md"
if "%CRT%"=="/MT" set "CRTSUF=mt"
if not exist "%PLUGDIR%" mkdir "%PLUGDIR%"

if not exist "%XSISDK_ROOT%\include\xsi_application.h" (
  echo Softimage SDK not found at "%XSISDK_ROOT%".
  goto fail
)
if not exist "%FBXSDK_ROOT%\include\fbxsdk.h" (
  echo FBX SDK not found at "%FBXSDK_ROOT%": set FBXSDK_ROOT.
  goto fail
)
set "FBXLIB=%FBXSDK_ROOT%\lib\x64\release"
cl /nologo /W3 /EHsc /std:c++17 /O2 %CRT% /LD /D_WINDOWS /DWIN64 /I src /I "%XSISDK_ROOT%\include" /I "%FBXSDK_ROOT%\include" /Fo:build\plugin\ src\plugin.cpp src\xsi_scene.cpp src\scene.cpp src\fbx_io.cpp src\textures.cpp src\gltf_io.cpp src\image_ops.cpp src\gltf_export.cpp src\xsi_materials.cpp src\xsi_extras.cpp src\xsi_skin.cpp /Fe:"%PLUGDIR%\XsiFbx.64.dll" /link /IMPLIB:build\plugin\XsiFbx.lib /LIBPATH:"%XSISDK_ROOT%\lib\nt-x86-64" sicppsdk.lib sicoresdk.lib "%FBXLIB%\libfbxsdk-%CRTSUF%.lib" "%FBXLIB%\libxml2-%CRTSUF%.lib" "%FBXLIB%\zlib-%CRTSUF%.lib" bcrypt.lib advapi32.lib user32.lib comdlg32.lib windowscodecs.lib ole32.lib
if errorlevel 1 goto fail
echo Built: %PLUGDIR%\XsiFbx.64.dll
exit /b 0
:fail
echo Build failed
exit /b 1
