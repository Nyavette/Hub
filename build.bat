@echo off
setlocal
if not "%~2"=="" goto usage
set "target=HubDev"
if "%~1"=="" goto build
if /i "%~1"=="dev" goto build
if /i not "%~1"=="release" goto usage
set "target=Hub"

:build
pushd "%~dp0" || exit /b 1
cmake -S app -B build\local -A x64 -DBUILD_TESTING=OFF
if errorlevel 1 goto done
cmake --build build\local --config Release --target %target% --parallel 4
if errorlevel 1 goto done
set "TEST_TIERS_NO_PAUSE=1"
call "app\tests\RunTests.bat"
:done
set "result=%errorlevel%"
popd
exit /b %result%

:usage
echo Usage: build.bat [dev^|release] 1>&2
exit /b 2
