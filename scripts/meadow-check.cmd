@echo off
rem Measures how many plants this computer can draw at 1920x1080 and 30 FPS (33.3 ms).
rem Usage: scripts\meadow-check.cmd   (build Release first, plug in the charger, close other programs)
rem Draws the test meadow with 0, 50000, 100000, 200000 and 400000 plants from two
rem places on both renderers, all of it twice, with the settings of the Laptop preset.
rem About ten minutes. The first run after an update can take a quarter of an hour more.
rem Results: build\meadow-check\summary.txt
setlocal enabledelayedexpansion
pushd "%~dp0.."
set "EXE=build\Release\bin\CarverEngine.exe"
set "OUT=build\meadow-check"
set "LEVEL=levels/Meadow.scene.json"
rem Camera: x,y,z,yaw,pitch. Eye height beside the path, and the hill above the valley.
set "EYE=2,1.5,50,2,-5"
set "HILL=-4,7.9,74,0,-13"
if not exist "%EXE%" (
  echo Build first: scripts\build.cmd Release
  exit /b 1
)
rem Git does not keep the models of the meadow. This writes the level and its trees again.
python tools\meadow_level.py
if errorlevel 1 (
  echo The trees and rocks of the meadow need Python once: python tools\meadow_level.py
  exit /b 1
)
if not exist "%OUT%" mkdir "%OUT%"
set "SUM=%OUT%\summary.txt"
"%EXE%" --gpu-info > "%SUM%"
rem A new driver or shader set compiles for a while. Automated runs stop after
rem 15 seconds, but the driver keeps what was finished, so repeat until one fits.
for %%R in (sdl vulkan) do (
  set "READY="
  for /l %%N in (1,1,50) do if not defined READY (
    echo Compiling shaders for %%R, attempt %%N...
    "%EXE%" %LEVEL% --renderer %%R --quality laptop --plants 50000 --play --offscreen --offscreen-size 640x360 --hide-ui --frames 3 --camera !EYE! --screenshot "%OUT%\warmup.bmp" >nul 2>&1
    if !errorlevel! equ 0 set "READY=1"
    if !errorlevel! equ 1 set "READY=no"
  )
  if not "!READY!"=="1" (
    >>"%SUM%" echo.
    >>"%SUM%" echo == %%R did not start or its shaders were not ready
    echo %%R did not get ready. Open the meadow once by hand, wait for the picture, close it and start again:
    echo   %EXE% %LEVEL% --renderer %%R --quality laptop --play
  )
)
for %%T in (1 2) do for %%V in (EYE HILL) do for %%R in (sdl vulkan) do for %%P in (0 50000 100000 200000 400000) do (
  echo Round %%T: %%V with %%R, %%P plants...
  call :measure %%T %%V %%R %%P
)
rem The same number of plants, drawn into the depth image first. Some graphics chips save time with it.
for %%R in (sdl vulkan) do call :measure 1 EYE %%R 100000 --plant-depth
type "%SUM%"
popd
exit /b 0

:measure
set "SHOT=%OUT%\%2-%3-%4-%1%5.bmp"
if exist "%SHOT%.render.txt" del "%SHOT%.render.txt"
"%EXE%" %LEVEL% --renderer %3 --quality laptop --plants %4 %5 --play --offscreen --bench --offscreen-size 1920x1080 --hide-ui --no-vsync --frames 200 --camera !%2! --screenshot "%SHOT%" >nul 2>&1
set "CODE=%errorlevel%"
>>"%SUM%" echo.
>>"%SUM%" echo == round %1, view %2, %3, %4 plants wanted %5, exit %CODE%
if exist "%SHOT%.render.txt" findstr /b /c:"GPU adapter" /c:"GPU driver" /c:"GPU samples" /c:"GPU guard" /c:"Renderer " /c:"Plants:" /c:"Plant budget" /c:"Mean Plants" /c:"Mean Opaque" /c:"CPU Frame" /c:"CPU Render" /c:"Process memory" "%SHOT%.render.txt" >> "%SUM%"
exit /b 0
