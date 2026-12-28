@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
set D=C:\Dev\Cave\build\Release\_deps
set L=C:/carver-scratch\wt\all\build\V
cl /nologo -DCAVE_TOOLS=1 -DGLM_ENABLE_EXPERIMENTAL -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DNDEBUG -DNOMINMAX -D_CRT_SECURE_NO_WARNINGS /EHsc /O2 -std:c++20 -MD /utf-8 /permissive- /Zc:preprocessor /bigobj -DMANIFOLD_PAR=-1 -I. -IC:/carver-scratch\wt\all\src -IC:/carver-scratch\wt\all\src\carver -IC:\Dev\CarverEngine\build\manifold\include -I%D%\glm-src -I%D%\json-src\include -I%D%\meshoptimizer-src\src -I%D%\enkits-src\src -I%D%\boost_describe-src\include -I%D%\boost_mp11-src\include -I%D%\fastnoiselite-src\Cpp  levels.cpp CaveMesh.cpp Terrain.cpp /link /OUT:levels.exe %L%\lib\carver.lib %L%\lib\engine.lib dxgi.lib %L%\_deps\manifold-build\lib\manifold.lib %L%\lib\meshoptimizer.lib %L%\lib\Jolt.lib %L%\lib\imgui.lib %L%\lib\SDL3.lib %L%\lib\im3d.lib %L%\lib\enkiTS.lib %L%\lib\volk.lib kernel32.lib user32.lib gdi32.lib shell32.lib ole32.lib oleaut32.lib uuid.lib comdlg32.lib advapi32.lib
