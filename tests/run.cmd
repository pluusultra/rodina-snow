@echo off
setlocal
if not defined GAME_ROOT set "GAME_ROOT=C:\rodina-urm"
set "stage=build\test-%RANDOM%-%RANDOM%"
mkdir "%stage%" || exit /b 1
cl %FLAGS% /DRODINA_ASI tests\archive.cpp resources\ResourceStream.cpp build\zstd.obj /Fobuild\ /Fe"%stage%\archive.exe" || exit /b 1
cl %FLAGS% tests\host.cpp /Fobuild\host.obj /Fe"%stage%\host.exe" || exit /b 1
copy /y dist\RodinaSnow.asi "%stage%\" >nul || exit /b 1
pushd "%stage%"
archive.exe || exit /b 1
host.exe || exit /b 1
popd
cl %FLAGS% tests\tests.cpp /Fobuild\tests.obj /Febuild\tests.exe d3d9.lib user32.lib || exit /b 1
pushd build
tests.exe || exit /b 1
popd
cl %FLAGS% tests\light.cpp /Fobuild\light.obj /Febuild\light.exe d3d9.lib user32.lib || exit /b 1
pushd build
light.exe || exit /b 1
popd
echo PASS tests
exit /b 0
