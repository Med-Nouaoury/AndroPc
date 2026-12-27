@echo off
rem Builds the speed test with Visual Studio, for 32 and for 64 bits.
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
set IN=%~dp0shaders.hlsl
call :build vcvars32.bat speedtest.exe || exit /b 1
call :build vcvars64.bat speedtest64.exe || exit /b 1
exit /b 0

:build
setlocal
call "%VS%\VC\Auxiliary\Build\%1" >nul
set OUT=%~dp0..\build\speedtest\%~n2
if not exist "%OUT%" mkdir "%OUT%"
fxc /nologo /O3 /T vs_5_0 /E vertex /Fh "%OUT%\vertex.h" "%IN%" >nul || exit /b 1
fxc /nologo /O3 /T ps_5_0 /E simple /Fh "%OUT%\simple.h" "%IN%" >nul || exit /b 1
fxc /nologo /O3 /T ps_5_0 /E costly /Fh "%OUT%\costly.h" "%IN%" >nul || exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /W4 /MT /I"%OUT%" "%~dp0speedtest.cpp" /Fo"%OUT%\\" /Fe"%OUT%\%2" d3d11.lib || exit /b 1
copy /y "%OUT%\%2" "%~dp0..\..\app\src\main\assets\engine\" >nul
exit /b 0
