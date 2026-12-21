@echo off
setlocal
cd /d "%~dp0"
if not exist "build\Release\bin\CarverEngine.exe" (
  echo Build CarverEngine Release before opening Three Knolls.
  pause
  exit /b 1
)
"build\Release\bin\CarverEngine.exe" "levels\ThreeKnolls.scene.json"
