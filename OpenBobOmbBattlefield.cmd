@echo off
setlocal
cd /d "%~dp0"
if not exist "build\Release\bin\CarverEngine.exe" (
  echo Build CarverEngine Release before opening Bob-omb Battlefield.
  pause
  exit /b 1
)
set "view="
if /i "%~1"=="overview" set "view=--camera 6.60286,14.2,91.69734,3,-8"
"build\Release\bin\CarverEngine.exe" "levels\BobOmbBattlefield.scene.json" %view%
