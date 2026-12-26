@echo off
rem Builds the DirectX 9 test program with Visual Studio.
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
set OUT=%~dp0..\build\gfxtest
if not exist "%OUT%" mkdir "%OUT%"
fxc /nologo /O3 /T vs_3_0 /E vertex /Fh "%OUT%\vertex.h" "%~dp0shaders.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T ps_3_0 /E pixel /Fh "%OUT%\pixel.h" "%~dp0shaders.hlsl" >nul || exit /b 1
cl /nologo /std:c11 /O2 /W4 /MT /arch:SSE2 /I"%OUT%" "%~dp0gfxtest.c" /Fo"%OUT%\\" /Fe"%OUT%\gfxtest.exe" d3d9.lib user32.lib winmm.lib || exit /b 1
copy /y "%OUT%\gfxtest.exe" "%~dp0..\..\app\src\main\assets\engine\" >nul
