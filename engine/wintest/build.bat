@echo off
rem Builds the Windows test program for 32 and 64 bits with Visual Studio.
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
setlocal
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
call :build wintest "/arch:SSE2" || exit /b 1
endlocal
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
call :build wintest64 "" || exit /b 1
exit /b 0

:build
set OUT=%~dp0..\build\%1
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /O2 /W4 /MT %~2 "%~dp0wintest.c" /Fo"%OUT%\\" /Fe"%OUT%\%1.exe" advapi32.lib || exit /b 1
copy /y "%OUT%\%1.exe" "%~dp0..\..\app\src\main\assets\engine\" >nul
exit /b 0
