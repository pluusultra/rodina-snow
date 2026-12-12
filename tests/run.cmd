@echo off
setlocal
if not defined GAME_ROOT set "GAME_ROOT=C:\rodina-urm"
set "stage=build\test-%RANDOM%-%RANDOM%"
mkdir "%stage%\moonloader" || exit /b 1
cl %FLAGS% /DRODINA_ASI tests\archive.cpp resources\ResourceStream.cpp build\zstd.obj /Fobuild\ /Fe"%stage%\archive.exe" || exit /b 1
cl %FLAGS% tests\host.cpp /Fobuild\host.obj /Fe"%stage%\host.exe" || exit /b 1
copy /y "%GAME_ROOT%\lua51.dll" "%stage%\" >nul || exit /b 1
copy /y dist\RodinaSnow.asi "%stage%\" >nul || exit /b 1
pushd "%stage%"
archive.exe || exit /b 1
host.exe || exit /b 1
fc /b moonloader\RodinaSnow.lua ..\..\game\bridge.lua >nul || exit /b 1
copy /y ..\..\plugin\compat\legacy-1.6.lua moonloader\RodinaSnow.lua >nul || exit /b 1
host.exe || exit /b 1
fc /b moonloader\RodinaSnow.lua.1.6.bak ..\..\plugin\compat\legacy-1.6.lua >nul || exit /b 1
fc /b moonloader\RodinaSnow.lua ..\..\game\bridge.lua >nul || exit /b 1
echo -- custom> user.txt
copy /y user.txt moonloader\RodinaSnow.lua >nul || exit /b 1
host.exe check-only || exit /b 1
fc /b moonloader\RodinaSnow.lua user.txt >nul || exit /b 1
echo PASS bridge, migration and custom script preservation
popd
cl %FLAGS% tests\tests.cpp /Fobuild\tests.obj /Febuild\tests.exe d3d9.lib user32.lib || exit /b 1
pushd build
tests.exe || exit /b 1
popd
echo PASS tests
exit /b 0




