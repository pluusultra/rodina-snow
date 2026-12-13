@echo off
setlocal
cd /d "%~dp0"
if not exist build mkdir build
if not defined VSCMD_ARG_TGT_ARCH goto setup
if /i "%VSCMD_ARG_TGT_ARCH%"=="x86" goto compile
:setup
for /f "usebackq tokens=*" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%v"
if not defined VSROOT set "VSROOT=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools"
call "%VSROOT%\VC\Auxiliary\Build\vcvars32.bat" || exit /b 1
:compile
node tools\package.cjs prepare || exit /b 1
fxc /nologo /O3 /T vs_3_0 /E vertex /Zpr /Fh build\snowVS.h /Vn snowVS engine\snow.hlsl || exit /b 1
fxc /nologo /O3 /T ps_3_0 /E pixel /Fh build\snowPS.h /Vn snowPS engine\snow.hlsl || exit /b 1
fxc /nologo /O3 /T ps_3_0 /E mist /Fh build\snowMist.h /Vn snowMist engine\snow.hlsl || exit /b 1
for %%e in (screenVS:vs:ScreenVS litPS:ps:LitPS composePS:ps:ComposePS shaftVS:vs:ShaftVS shaftPS:ps:ShaftPS) do for /f "tokens=1-3 delims=:" %%a in ("%%e") do fxc /nologo /O3 /T %%b_3_0 /E %%a /Fh build\light%%c.h /Vn light%%c engine\light.hlsl >nul || exit /b 1
set "FLAGS=/nologo /EHsc /O2 /MT /std:c++17 /Ibuild /Iengine /Iplugin /Iresources /Ithird_party\zstd"
cl /nologo /MT /O2 /c third_party\zstd\zstddeclib.c /Fobuild\zstd.obj || exit /b 1
cl %FLAGS% /DRODINA_ASI /LD engine\snow.cpp plugin\entry.cpp resources\ResourceStream.cpp build\zstd.obj /Fobuild\ /Febuild\plugin.dll /link /IMPLIB:build\plugin.lib || exit /b 1
node tools\package.cjs pack || exit /b 1
if /i "%~1"=="test" goto test
exit /b 0
:test
call tests\run.cmd || exit /b 1
exit /b 0

