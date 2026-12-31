@echo off
rem Builds the DirectX 11 and 12 test program with Visual Studio.
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
set OUT=%~dp0..\build\gfxtest64
set IN=%~dp0shaders.hlsl
if not exist "%OUT%" mkdir "%OUT%"
fxc /nologo /O3 /T vs_5_0 /E vertex /Fh "%OUT%\vertex11.h" "%IN%" >nul || exit /b 1
fxc /nologo /O3 /T ps_5_0 /E pixel /Fh "%OUT%\pixel11.h" "%IN%" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E compute /Fh "%OUT%\compute11.h" "%IN%" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E main /Fh "%OUT%\textures.h" "%~dp0textures.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E main /D LAYERS=1 /Fh "%OUT%\layers.h" "%~dp0textures.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E main /D CUBE=1 /Fh "%OUT%\cube.h" "%~dp0textures.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E main /Fh "%OUT%\speed.h" "%~dp0speed.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E main /D STEP=1 /Fh "%OUT%\pace_step.h" "%~dp0pace.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E main /D STEP=1 /D GATHER=1 /Fh "%OUT%\pace_gather.h" "%~dp0pace.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E main /D PREPARE=1 /Fh "%OUT%\pace_prepare.h" "%~dp0pace.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E main /D PICTURE=1 /Fh "%OUT%\pace_picture.h" "%~dp0pace.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E main /D ROOM=1 /Fh "%OUT%\pace_room.h" "%~dp0pace.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T vs_5_0 /E main /D MESH=1 /Fh "%OUT%\pace_mesh.h" "%~dp0pace.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T ps_5_0 /E main /D LAYERS=1 /Fh "%OUT%\pace_layers.h" "%~dp0pace.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T ps_5_0 /E main /D MARK=1 /Fh "%OUT%\pace_mark.h" "%~dp0pace.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E main /D FILL=1 /Fh "%OUT%\pace_fill.h" "%~dp0pace.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E main /D NEAR=1 /Fh "%OUT%\pace_near.h" "%~dp0pace.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E main /D FAR=1 /Fh "%OUT%\pace_far.h" "%~dp0pace.hlsl" >nul || exit /b 1
dxc -nologo -O3 -T vs_6_0 -E vertex -Fh "%OUT%\vertex12.h" "%IN%" >nul || exit /b 1
dxc -nologo -O3 -T ps_6_0 -E pixel -Fh "%OUT%\pixel12.h" "%IN%" >nul || exit /b 1
dxc -nologo -O3 -T cs_6_0 -E compute -Fh "%OUT%\compute12.h" "%IN%" >nul || exit /b 1
dxc -nologo -O3 -T cs_6_0 -E main -Fh "%OUT%\later_many.h" "%~dp0later.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T cs_5_0 /E main /Fh "%OUT%\fewer.h" "%~dp0fewer.hlsl" >nul || exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /W4 /MT /I"%OUT%" "%~dp0gfxtest64.cpp" "%~dp0textures.cpp" "%~dp0pace.cpp" "%~dp0later.cpp" "%~dp0fewer.cpp" /Fo"%OUT%\\" /Fe"%OUT%\gfxtest64.exe" d3d11.lib d3d12.lib dxgi.lib user32.lib || exit /b 1
copy /y "%OUT%\gfxtest64.exe" "%~dp0..\..\app\src\main\assets\engine\" >nul
