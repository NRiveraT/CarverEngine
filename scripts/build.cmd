@echo off
rem Build CarverEngine with Ninja.  Usage: scripts\build.cmd [Debug|Release] [target]
rem Output: build\<config>\bin\CarverEngine.exe  (levels/ is found from the exe; any current directory works)
setlocal

set "ROOT=%~dp0.."
set "CFG=%~1"
if "%CFG%"=="" set "CFG=Debug"
set "TARGET=%~2"
set "BUILD=%ROOT%\build\%CFG%"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH (
  echo ERROR: no Visual Studio with the C++ workload found.
  exit /b 1
)
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1
set "PATH=%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"

if not exist "%BUILD%\build.ninja" (
  cmake -S "%ROOT%" -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=%CFG% || exit /b 1
)
if "%TARGET%"=="" (
  cmake --build "%BUILD%" || exit /b 1
) else (
  cmake --build "%BUILD%" --target %TARGET% || exit /b 1
)

