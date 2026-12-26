@echo off
rem Builds the controller library with Visual Studio. It needs no other library than Windows itself.
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
set OUT=%~dp0..\build\gamepad
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /std:c11 /O2 /W4 /GS- /arch:SSE2 /LD "%~dp0gamepad.c" /Fo"%OUT%\\" /Fe"%OUT%\xinput.dll" /link /NODEFAULTLIB /ENTRY:DllEntry /DEF:"%~dp0gamepad.def" kernel32.lib || exit /b 1
cl /nologo /std:c11 /O2 /W4 /MT "%~dp0padtest.c" /Fo"%OUT%\\" /Fe"%OUT%\padtest.exe" >nul || exit /b 1
copy /y "%OUT%\xinput.dll" "%~dp0..\..\app\src\main\assets\engine\" >nul
