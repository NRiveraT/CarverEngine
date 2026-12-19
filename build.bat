@echo off
rem Double-click to build Cave (Release), run the unit tests and, if you like, start it.
rem From a terminal:  build.bat [debug^|release] [notest] [nopause] [target]
rem   debug / release  configuration (default release: Carver needs it, Debug is ~10x slower)
rem   notest           skip the unit tests
rem   nopause          never wait for a key or ask to run (for scripts)
rem   target           build just that target, e.g. CarverEngineTests (skips the tests)
setlocal EnableExtensions
cd /d "%~dp0"
for /f %%a in ('echo prompt $E ^| cmd') do set "ESC=%%a"

set "CFG=Release"
set "TEST=1"
set "WAIT=1"
set "TARGET="
:args
if "%~1"=="" goto argsdone
if /i "%~1"=="debug" set "CFG=Debug"& goto nextarg
if /i "%~1"=="release" set "CFG=Release"& goto nextarg
if /i "%~1"=="notest" set "TEST=0"& goto nextarg
if /i "%~1"=="nopause" set "WAIT=0"& goto nextarg
set "TARGET=%~1"
set "TEST=0"
:nextarg
shift
goto args
:argsdone

echo Building CarverEngine (%CFG%)...
if defined TARGET echo Target: %TARGET%
call scripts\build.cmd %CFG% %TARGET%
if errorlevel 1 goto failed

if "%TEST%"=="1" (
  echo.
  echo Running unit tests...
  "build\%CFG%\bin\CarverEngineTests.exe" > "%TEMP%\cave_tests.log" 2>&1
  if errorlevel 1 (
    type "%TEMP%\cave_tests.log"
    echo %ESC%[91mTESTS FAILED%ESC%[0m  ^(full log: %TEMP%\cave_tests.log^)
    goto stop
  )
  findstr /c:"test cases:" "%TEMP%\cave_tests.log"
)

echo.
echo %ESC%[92mBUILD OK%ESC%[0m  build\%CFG%\bin\CarverEngine.exe
if "%WAIT%"=="0" exit /b 0
choice /c YN /t 10 /d N /m "Run CarverEngine now (N in 10 s)"
if errorlevel 2 exit /b 0
start "" /d "%~dp0" "build\%CFG%\bin\CarverEngine.exe" levels\main.scene.json
exit /b 0

:failed
echo.
echo %ESC%[91mBUILD FAILED%ESC%[0m  (see the errors above)
:stop
if "%WAIT%"=="1" pause
exit /b 1

