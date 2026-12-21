@echo off
setlocal
cd /d "%~dp0"
set CMAKE_BUILD_PARALLEL_LEVEL=3
call scripts\build.cmd Release CarverEngineTests
if errorlevel 1 exit /b 1
build\Release\bin\CarverEngineTests.exe --no-version --test-case="35F*"
exit /b %errorlevel%
