@echo off
rem Measures this computer against the 1920x1080, 30 FPS (33.3 ms) floor.
rem Usage: scripts\laptop-check.cmd   (build Release first, plug in the charger)
rem Runs three levels on both renderers, offscreen, about a minute in all.
rem Results: build\laptop-check\summary.txt
setlocal enabledelayedexpansion
set "ROOT=%~dp0.."
set "EXE=%ROOT%\build\Release\bin\CarverEngine.exe"
set "OUT=%ROOT%\build\laptop-check"
if not exist "%EXE%" (
  echo Build first: scripts\build.cmd Release
  exit /b 1
)
if not exist "%OUT%" mkdir "%OUT%"
set "SUM=%OUT%\summary.txt"
"%EXE%" --gpu-info > "%SUM%"
for %%L in (BobOmbBattlefield AlpineStudy Sponza) do for %%R in (sdl vulkan) do (
  echo Measuring %%L with %%R...
  "%EXE%" levels/%%L.scene.json --renderer %%R --play --offscreen --bench --offscreen-size 1920x1080 --hide-ui --no-vsync --frames 200 --screenshot "%OUT%\%%L-%%R.bmp" >nul 2>&1
  set "CODE=!errorlevel!"
  >>"%SUM%" echo.
  >>"%SUM%" echo == %%L %%R, exit !CODE!
  if exist "%OUT%\%%L-%%R.bmp.render.txt" findstr /b /c:"GPU adapter" /c:"GPU driver" /c:"GPU samples" /c:"GPU guard" /c:"Mean " /c:"CPU Frame" /c:"CPU Render" /c:"CPU Wait" /c:"Scene " "%OUT%\%%L-%%R.bmp.render.txt" >> "%SUM%"
)
type "%SUM%"
