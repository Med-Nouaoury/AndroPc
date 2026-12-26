@echo off
rem Builds the program that reads the texts of windows, with Visual Studio.
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
if not exist "%~dp0..\build\wintext" mkdir "%~dp0..\build\wintext"
cl /nologo /O2 /W4 /MT /arch:SSE2 "%~dp0wintext.c" /Fo"%~dp0..\build\wintext\\" /Fe"%~dp0..\build\wintext\wintext.exe" user32.lib
copy /y "%~dp0..\build\wintext\wintext.exe" "%~dp0..\..\app\src\main\assets\engine\" >nul
