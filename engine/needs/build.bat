@echo off
rem Builds the programs that check what kinds of games need, for 32 and 64 bits, with Visual Studio and .NET's compiler.
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
set OUT=%~dp0..\build\needs
set ASSETS=%~dp0..\..\app\src\main\assets\engine
if not exist "%OUT%" mkdir "%OUT%"
setlocal
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
call :build needs "/arch:SSE2" || exit /b 1
endlocal
setlocal
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
call :build needs64 "" || exit /b 1
endlocal
set NET=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe
"%NET%" /nologo /optimize /platform:x86 /out:"%OUT%\needsnet.exe" "%~dp0needsnet.cs" /r:System.Xml.Linq.dll || exit /b 1
"%NET%" /nologo /optimize /platform:x64 /out:"%OUT%\needsnet64.exe" "%~dp0needsnet.cs" /r:System.Xml.Linq.dll || exit /b 1
for %%f in (needs needs64 needsnet needsnet64) do copy /y "%OUT%\%%f.exe" "%ASSETS%\" >nul
exit /b 0

:build
if not exist "%OUT%\%1" mkdir "%OUT%\%1"
rc /nologo /fo "%OUT%\%1\needs.res" "%~dp0needs.rc" || exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /W3 /MT %~2 "%~dp0needs.cpp" "%~dp0old.cpp" "%OUT%\%1\needs.res" /Fo"%OUT%\%1\\" /Fe"%OUT%\%1.exe" user32.lib gdi32.lib ole32.lib opengl32.lib mfplat.lib mfreadwrite.lib mfuuid.lib strmiids.lib dxguid.lib secur32.lib winhttp.lib winmm.lib || exit /b 1
exit /b 0
