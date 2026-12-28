@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /EHsc /O2 /std:c++20 /MD /utf-8 /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /fp:precise /arch:AVX2 land.cpp /link /OUT:land.exe
