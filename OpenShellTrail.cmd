@echo off
cd /d "%~dp0"
setlocal
set "CMAKE_BUILD_PARALLEL_LEVEL=2"
rem Keep the executable and offline shaders in sync after an interrupted link.
call scripts\build.cmd Release CarverEngine || exit /b 1
build\Release\bin\CarverEngine.exe levels/shell-trail.scene.json --select Trailhead

