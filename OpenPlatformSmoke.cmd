@echo off
setlocal
cd /d "%~dp0"
set "editor=build\Release\bin\CarverEngine.exe"
if exist "build\Release\bin\CarverEngine-35F.exe" (
  for /f "delims=" %%F in ('dir /b /o:d /a:-d "build\Release\bin\CarverEngine.exe" "build\Release\bin\CarverEngine-35F.exe" 2^>nul') do set "editor=build\Release\bin\%%F"
)
if not exist "%editor%" (
  echo Build the Release editor before opening PlatformSmoke.
  pause
  exit /b 1
)
"%editor%" "levels\PlatformSmoke.scene.json" --camera 0,3.5,4,0,-10
