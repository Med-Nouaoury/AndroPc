@echo off
rem Builds the controller library for 32 and 64 bits with Visual Studio. It needs no other library than Windows itself.
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
setlocal
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
call :build gamepad xinput padtest "/arch:SSE2" || exit /b 1
endlocal
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
call :build gamepad64 xinput64 padtest64 "" || exit /b 1
exit /b 0

:build
set OUT=%~dp0..\build\%1
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /std:c11 /O2 /W4 /GS- %~4 /LD "%~dp0gamepad.c" /Fo"%OUT%\\" /Fe"%OUT%\%2.dll" /link /NODEFAULTLIB /ENTRY:DllEntry /DEF:"%~dp0%1.def" kernel32.lib || exit /b 1
cl /nologo /std:c11 /O2 /W4 /GS- %~4 /LD /DPADS_FILE=L\"pads.test\" "%~dp0gamepad.c" /Fo"%OUT%\\" /Fe"%OUT%\%3.dll" /link /NODEFAULTLIB /ENTRY:DllEntry /DEF:"%~dp0%1.def" kernel32.lib || exit /b 1
cl /nologo /std:c11 /O2 /W4 /MT "%~dp0padtest.c" /Fo"%OUT%\\" /Fe"%OUT%\%3.exe" >nul || exit /b 1
pushd "%OUT%" && .\%3.exe .\%2.dll .\%3.dll || exit /b 1
popd
copy /y "%OUT%\%2.dll" "%~dp0..\..\app\src\main\assets\engine\" >nul
exit /b 0
