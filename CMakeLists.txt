cmake_minimum_required(VERSION 3.25)
project(CarverEngine C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
  message(FATAL_ERROR "In-source builds are not allowed. Use scripts\\build.cmd")
endif()
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# Tools (live editor + Carver) are compiled out of a shipping build.
option(CAVE_TOOLS "Build the live editor and Carver" ON)
option(CAVE_TESTS "Build unit tests" ON)

# ---------------------------------------------------------------------------
# Dependencies: fetched from source, pinned to exact tags/commits.
# ---------------------------------------------------------------------------
include(FetchContent)

set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL.git GIT_TAG release-3.4.16 GIT_SHALLOW TRUE)

FetchContent_Declare(glm GIT_REPOSITORY https://github.com/g-truc/glm.git GIT_TAG 1.0.3 GIT_SHALLOW TRUE)
FetchContent_Declare(json GIT_REPOSITORY https://github.com/nlohmann/json.git GIT_TAG v3.12.0 GIT_SHALLOW TRUE)
FetchContent_Declare(meshoptimizer GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git GIT_TAG v1.2 GIT_SHALLOW TRUE)

# Jolt: its settings become PUBLIC compile definitions; engine and library must agree.
set(OVERRIDE_CXX_FLAGS              OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION    OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS             OFF CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE   OFF CACHE BOOL "" FORCE)
set(ENABLE_OBJECT_STREAM            OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL                  OFF CACHE BOOL "" FORCE)
set(TARGET_UNIT_TESTS               OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD              OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST         OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES                  OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER                   OFF CACHE BOOL "" FORCE)
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
set(JPH_USE_VK   OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL  OFF CACHE BOOL "" FORCE)
set(JPH_USE_CPU_COMPUTE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(JoltPhysics GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git GIT_TAG v5.6.0 GIT_SHALLOW TRUE SOURCE_SUBDIR Build)

FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.92.9-docking GIT_SHALLOW TRUE)
FetchContent_Declare(im3d GIT_REPOSITORY https://github.com/john-chapman/im3d.git GIT_TAG 3fd7afaf3192ed50bca29c191969aa41252b53d5 SOURCE_SUBDIR no-cmake-here)
FetchContent_Declare(par GIT_REPOSITORY https://github.com/prideout/par.git GIT_TAG 68e1215a055ccbeae378dd5969e09d0c79963a4a SOURCE_SUBDIR no-cmake-here)
FetchContent_Declare(boost_describe GIT_REPOSITORY https://github.com/boostorg/describe.git GIT_TAG boost-1.92.0 GIT_SHALLOW TRUE SOURCE_SUBDIR no-cmake-here)
FetchContent_Declare(boost_mp11 GIT_REPOSITORY https://github.com/boostorg/mp11.git GIT_TAG boost-1.92.0 GIT_SHALLOW TRUE SOURCE_SUBDIR no-cmake-here)
FetchContent_Declare(enkiTS GIT_REPOSITORY https://github.com/dougbinks/enkiTS.git GIT_TAG v1.11 GIT_SHALLOW TRUE SOURCE_SUBDIR no-cmake-here)
FetchContent_Declare(FastNoiseLite GIT_REPOSITORY https://github.com/Auburn/FastNoiseLite.git GIT_TAG v1.1.1 GIT_SHALLOW TRUE SOURCE_SUBDIR no-cmake-here)
FetchContent_Declare(doctest GIT_REPOSITORY https://github.com/doctest/doctest.git GIT_TAG v2.5.2 GIT_SHALLOW TRUE SOURCE_SUBDIR no-cmake-here)

# Editor icons: Lucide's icon font and IconFontCppHeaders' codepoint macros.
# The header (generated from lucide-static "latest") was checked against
# lucide-static 1.92.0: all of its 1962 codepoints match.
# Carver's own Vulkan backend (src/engine/gpu/vk). Same versions as GameEngine.
FetchContent_Declare(volk GIT_REPOSITORY https://github.com/zeux/volk.git GIT_TAG vulkan-sdk-1.4.341.0 GIT_SHALLOW TRUE SOURCE_SUBDIR no-cmake-here)
FetchContent_Declare(VMA GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE SOURCE_SUBDIR no-cmake-here)
FetchContent_Declare(IconFontCppHeaders GIT_REPOSITORY https://github.com/juliettef/IconFontCppHeaders.git
  GIT_TAG 210b5a399a64270674560d633638952d1e8d804d SOURCE_SUBDIR no-cmake-here)

FetchContent_MakeAvailable(SDL3 glm json meshoptimizer JoltPhysics imgui im3d par
                           boost_describe boost_mp11 enkiTS FastNoiseLite doctest IconFontCppHeaders volk VMA)
if(CAVE_TOOLS)
  set(LUCIDE_TTF "${CMAKE_BINARY_DIR}/bin/fonts/lucide.ttf")
  file(DOWNLOAD https://unpkg.com/lucide-static@1.92.0/font/lucide.ttf "${LUCIDE_TTF}"
    EXPECTED_HASH SHA256=3266f3a86f885dbff6964edb5371cd7acb45905f2a26c3fd9089ba71c351055b)
endif()

# Small libraries built here, from their sources.
add_library(imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/imgui_demo.cpp
  ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends ${imgui_SOURCE_DIR}/misc/cpp)
target_link_libraries(imgui PUBLIC SDL3::SDL3)
# Tells src/engine/ScriptHooks.cpp where buttons and fields are, only while a script of an automated run asks.
target_compile_definitions(imgui PUBLIC IMGUI_ENABLE_TEST_ENGINE)
# ImGui's SDL GPU backend draws through the same call table as the renderer.
if(MSVC)
  set(_force_include "/FI${CMAKE_SOURCE_DIR}/src/engine/gpu/GpuApi.h")
else()
  set(_force_include "-include${CMAKE_SOURCE_DIR}/src/engine/gpu/GpuApi.h")
endif()
set_source_files_properties(${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp PROPERTIES COMPILE_OPTIONS "${_force_include}")

add_library(im3d STATIC ${im3d_SOURCE_DIR}/im3d.cpp)
target_include_directories(im3d PUBLIC ${im3d_SOURCE_DIR})

add_library(enkiTS STATIC ${enkits_SOURCE_DIR}/src/TaskScheduler.cpp)
target_include_directories(enkiTS PUBLIC ${enkits_SOURCE_DIR}/src)

# Vulkan entry points and allocator. The SDK already needed for dxc has the headers.
find_path(VULKAN_HEADERS vulkan/vulkan.h HINTS "$ENV{VULKAN_SDK}/Include" REQUIRED)
add_library(volk STATIC ${volk_SOURCE_DIR}/volk.c)
target_include_directories(volk PUBLIC ${volk_SOURCE_DIR} ${vma_SOURCE_DIR}/include ${VULKAN_HEADERS})
target_compile_definitions(volk PUBLIC VK_NO_PROTOTYPES)

add_library(headeronly INTERFACE)
target_include_directories(headeronly INTERFACE
  ${par_SOURCE_DIR}
  ${boost_describe_SOURCE_DIR}/include ${boost_mp11_SOURCE_DIR}/include
  ${fastnoiselite_SOURCE_DIR}/Cpp
  ${doctest_SOURCE_DIR})

# ---------------------------------------------------------------------------
# Shaders: HLSL -> SPIR-V with the Vulkan SDK's dxc, into bin/shaders/.
# Each .hlsl has VSMain and PSMain.
# ---------------------------------------------------------------------------
find_program(DXC dxc HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED)
file(GLOB SHADER_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/shaders/*.hlsl")
# Every shader depends on every header. A list by hand would leave stale shaders
# behind the first time someone forgets an entry.
file(GLOB SHADER_HEADERS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/shaders/*.hlsli")
set(SHADER_OUT "${CMAKE_BINARY_DIR}/bin/shaders")
set(SHADER_OUTPUTS)
foreach(src IN LISTS SHADER_SOURCES)
  get_filename_component(name ${src} NAME_WE)
  set(stages vert frag)
  set(shader_dependencies)
  set(shader_options)
  if(name MATCHES "^(air|cloud_(noise|light)|fog(_integrate|_march|_resolve)?|scene_cull|cluster_(cull|pack)|scene_depth|scene_grid|skin_pose|exposure|water_waves|plant_(place|push|count))$")
    set(stages comp)
  elseif(name MATCHES "^water_(scene|foam|lace|line|flow|coast|sheet|wet|ripple)$")
    set(stages frag)
  elseif(name STREQUAL "water_vertex")
    set(stages vert)
  elseif(name MATCHES "^water(_under)?$")
    set(stages frag)
    set(shader_dependencies ${CMAKE_SOURCE_DIR}/shaders/mesh.hlsl ${CMAKE_SOURCE_DIR}/shaders/water.hlsl)
  elseif(name MATCHES "^fsr_(easu|rcas)$")
    set(stages frag)
    # The unmodified GPUOpen math header uses HLSL 2018 vector conditionals.
    set(shader_options -HV 2018)
    set(shader_dependencies ${CMAKE_SOURCE_DIR}/third_party/ffx-fsr/ffx_a.h ${CMAKE_SOURCE_DIR}/third_party/ffx-fsr/ffx_fsr1.h)
  elseif(name MATCHES "^occlusion")
    set(stages frag)
    set(shader_dependencies ${CMAKE_SOURCE_DIR}/shaders/occlusion_lamps.hlsl ${CMAKE_SOURCE_DIR}/shaders/occlusion_sun.hlsl)
  elseif(name MATCHES "^smaa_")
    if(NOT name STREQUAL "smaa_motion")
      set(stages frag)
    endif()
    set(shader_dependencies ${CMAKE_SOURCE_DIR}/third_party/smaa/SMAA.hlsl)
  elseif(name MATCHES "^mesh_((probe_)?lit|((probe_)?lit_)?opaque|lit_cutout|submerged)$")
    set(stages frag)
    set(shader_dependencies ${CMAKE_SOURCE_DIR}/shaders/mesh.hlsl)
  elseif(name MATCHES "^(scene_(mesh|multi|shadow)|rock_shadow)$")
    set(stages vert)
    if(name STREQUAL "scene_multi")
      set(shader_dependencies ${CMAKE_SOURCE_DIR}/shaders/scene_mesh.hlsl)
    endif()
  endif()
  foreach(stage IN LISTS stages)
    if(stage STREQUAL "comp")
      set(profile cs_6_0)
      set(entry CSMain)
    elseif(stage STREQUAL "vert")
      set(profile vs_6_0)
      set(entry VSMain)
    else()
      set(profile ps_6_0)
      set(entry PSMain)
    endif()
    set(out "${SHADER_OUT}/${name}.${stage}.spv")
    add_custom_command(OUTPUT ${out}
      COMMAND ${CMAKE_COMMAND} -E make_directory ${SHADER_OUT}
      COMMAND ${DXC} -spirv ${shader_options} -T ${profile} -E ${entry} -I ${CMAKE_SOURCE_DIR}/shaders -Fo ${out} ${src}
      DEPENDS ${src} ${shader_dependencies} ${SHADER_HEADERS}
      COMMENT "dxc ${name}.${stage}"
      VERBATIM)
    list(APPEND SHADER_OUTPUTS ${out})
    # The surface shaders once more, for a backend with a texture table.
    if(stage STREQUAL "frag" AND name MATCHES "^mesh(_|$)")
      set(table "${SHADER_OUT}/${name}_table.${stage}.spv")
      add_custom_command(OUTPUT ${table}
        COMMAND ${DXC} -spirv -fspv-target-env=vulkan1.2 -D CARVER_TABLE=1 -T ${profile} -E ${entry} -I ${CMAKE_SOURCE_DIR}/shaders -Fo ${table} ${src}
        DEPENDS ${out}
        COMMENT "dxc ${name}_table.${stage}"
        VERBATIM)
      list(APPEND SHADER_OUTPUTS ${table})
    endif()
  endforeach()
endforeach()
add_custom_target(shaders ALL DEPENDS ${SHADER_OUTPUTS})

# ---------------------------------------------------------------------------
# Engine (always) - small, no tool code.
# ---------------------------------------------------------------------------
file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/engine/*.cpp")
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/game/*.cpp")
foreach(opt MANIFOLD_TEST MANIFOLD_CROSS_SECTION MANIFOLD_STRICT BUILD_SHARED_LIBS)
  set(${opt} OFF CACHE BOOL "" FORCE)
endforeach()
FetchContent_Declare(manifold GIT_REPOSITORY https://github.com/elalish/manifold.git GIT_TAG 798d83c8d7fabcddd23c1617097b95ba40f2597c)
FetchContent_MakeAvailable(manifold)

# Headers that nearly every file reads, compiled once for all targets. Saves about a third of the build time.
# The compiled form is 258 MB, so there is one of it. It fits only targets with these settings, therefore they stand here.
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/common_headers.cpp" CONTENT "// Empty on purpose: this target exists for its precompiled headers.\n")
add_library(common_headers STATIC "${CMAKE_BINARY_DIR}/common_headers.cpp")
target_include_directories(common_headers PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(common_headers PUBLIC
  GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_ENABLE_EXPERIMENTAL NOMINMAX _CRT_SECURE_NO_WARNINGS
  $<$<BOOL:${CAVE_TOOLS}>:CAVE_TOOLS=1>)
target_link_libraries(common_headers PUBLIC manifold SDL3::SDL3 glm::glm nlohmann_json::nlohmann_json
  meshoptimizer Jolt imgui im3d enkiTS headeronly)
if(MSVC)
  # 4605: a target may define more than the headers were compiled with, for example a path. None of these headers reads it.
  target_compile_options(common_headers PUBLIC /W3 /utf-8 /permissive- /Zc:preprocessor /bigobj /wd4605)
endif()
target_precompile_headers(common_headers PRIVATE
  <algorithm> <array> <atomic> <bit> <chrono> <cmath> <cstdint> <cstdio> <cstring> <filesystem> <fstream> <functional>
  <future> <limits> <map> <memory> <mutex> <optional> <random> <set> <span> <sstream> <stdexcept> <string> <thread>
  <unordered_map> <utility> <vector>
  <glm/glm.hpp> <glm/gtc/matrix_transform.hpp> <glm/gtc/packing.hpp> <glm/gtc/quaternion.hpp>
  <nlohmann/json.hpp> <SDL3/SDL.h> <imgui.h>)
function(cave_common_headers target)
  target_precompile_headers(${target} REUSE_FROM common_headers)
endfunction()

# Mountains kilometres wide, a height field beside the voxel rock.
file(GLOB PEAKS_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/peaks/*.cpp")
add_library(peaks STATIC ${PEAKS_SOURCES})
target_link_libraries(peaks PUBLIC common_headers)
cave_common_headers(peaks)
# Puts measured or generated land into the file that a level reads.
add_executable(PeaksFile "${CMAKE_SOURCE_DIR}/tools/peaks/main.cpp")
target_link_libraries(PeaksFile PRIVATE peaks)
cave_common_headers(PeaksFile)

add_library(engine STATIC ${ENGINE_SOURCES} ${GAME_SOURCES})
include(src/engine/gpu/GpuTimers.cmake)
if(WIN32)
  target_link_libraries(engine PUBLIC dxgi)
endif()
# clusterlod.h, which src/engine/scene/ClusterTree.cpp compiles.
target_include_directories(engine PRIVATE ${meshoptimizer_SOURCE_DIR}/demo)
# Fallback for finding levels/ when the exe has been moved out of the tree.
target_compile_definitions(engine PRIVATE CAVE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(engine PUBLIC common_headers peaks PRIVATE volk)
cave_common_headers(engine)

# Mountains and erosion: plain C++ without any other library.
file(GLOB LAND_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/land/*.cpp")
add_library(land STATIC ${LAND_SOURCES})
target_include_directories(land PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(land PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
if(MSVC)
  target_compile_options(land PRIVATE /W3 /utf-8 /permissive- /fp:precise)
  # Runs only on processors that have it, see HasAvx2()
  set_source_files_properties(${CMAKE_SOURCE_DIR}/src/land/LandKernelsAvx2.cpp PROPERTIES COMPILE_OPTIONS /arch:AVX2)
else()
  target_compile_options(land PRIVATE -ffp-contract=off)
  set_source_files_properties(${CMAKE_SOURCE_DIR}/src/land/LandKernelsAvx2.cpp PROPERTIES COMPILE_OPTIONS -mavx2)
endif()

# Carver core: no GPU dependencies, unit-testable.
file(GLOB_RECURSE CARVER_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/carver/*.cpp")
if(CARVER_SOURCES)
  add_library(carver STATIC ${CARVER_SOURCES})
  target_link_libraries(carver PUBLIC engine land)
  cave_common_headers(carver)
endif()

set(APP_SOURCES "${CMAKE_SOURCE_DIR}/src/main.cpp" "${CMAKE_SOURCE_DIR}/src/runtime/RegionPlayer.cpp"
    "${CMAKE_SOURCE_DIR}/src/runtime/RegionLighting.cpp")
if(CAVE_TOOLS)
  file(GLOB_RECURSE TOOL_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/src/live/*.cpp" "${CMAKE_SOURCE_DIR}/src/carver_ui/*.cpp")
  list(APPEND APP_SOURCES ${TOOL_SOURCES})
endif()
add_executable(CarverEngine ${APP_SOURCES})
if(CAVE_TOOLS)
  target_include_directories(CarverEngine PRIVATE ${iconfontcppheaders_SOURCE_DIR})
endif()
target_link_libraries(CarverEngine PRIVATE engine $<TARGET_NAME_IF_EXISTS:carver>)
cave_common_headers(CarverEngine)
add_dependencies(CarverEngine shaders)
set_target_properties(CarverEngine PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

if(CAVE_TESTS)
  enable_testing()
  file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/tests/*.cpp")
  list(FILTER TEST_SOURCES EXCLUDE REGEX "/fence_model/")
  # The three small programs share their files with the large one, so each file is compiled once.
  add_library(test_main OBJECT tests/test_main.cpp)
  # Isolated CPU checks. No app entry point, renderer startup or shader target.
  add_library(terrain_tests OBJECT tests/test_carver.cpp tests/test_shapes.cpp tests/test_terrain.cpp
    tests/test_terrain_columns.cpp tests/test_material_coverage.cpp
    tests/test_terrain_subdivision.cpp tests/test_terrain_refinement.cpp
    tests/test_sculpt_preview.cpp tests/test_sculpt_relax.cpp
    tests/test_sculpt_field.cpp tests/test_surface_brush.cpp tests/test_sculpt_mesh.cpp
    tests/test_sculpt_spaces.cpp tests/test_compound_projection.cpp)
  add_library(lighting_tests OBJECT tests/test_irradiance.cpp tests/test_local_shadows.cpp tests/test_shadow_filter.cpp
    tests/test_depth_pyramid.cpp tests/test_device_render.cpp tests/test_gpu_pass_meter.cpp tests/test_world_lighting.cpp tests/test_sky_visibility.cpp)
  # Actors, logic board and the runtime actor world: engine only, no Carver or lighting code.
  add_library(gameplay_tests OBJECT tests/test_actor.cpp tests/test_gameplay.cpp tests/test_player_logic.cpp)
  foreach(group test_main terrain_tests lighting_tests gameplay_tests)
    get_target_property(shared ${group} SOURCES)
    foreach(file ${shared})
      list(REMOVE_ITEM TEST_SOURCES "${CMAKE_SOURCE_DIR}/${file}")
    endforeach()
  endforeach()
  foreach(group terrain_tests lighting_tests)
    target_link_libraries(${group} PRIVATE carver)
  endforeach()
  foreach(group test_main gameplay_tests)
    target_link_libraries(${group} PRIVATE engine)
  endforeach()
  foreach(group terrain_tests lighting_tests gameplay_tests)
    cave_common_headers(${group})
  endforeach()
  add_executable(CarverEngineTests ${TEST_SOURCES} $<TARGET_OBJECTS:test_main> $<TARGET_OBJECTS:terrain_tests>
    $<TARGET_OBJECTS:lighting_tests> $<TARGET_OBJECTS:gameplay_tests>)
  target_link_libraries(CarverEngineTests PRIVATE engine $<TARGET_NAME_IF_EXISTS:carver>)
  target_include_directories(CarverEngineTests PRIVATE ${iconfontcppheaders_SOURCE_DIR})  # the table of tools names its icons
  cave_common_headers(CarverEngineTests)
  add_test(NAME CarverEngineTests COMMAND CarverEngineTests)
  add_test(NAME PlaySmoke COMMAND CarverEngineTests --test-case=35F*)
  set_tests_properties(PlaySmoke PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 60)
  add_executable(TerrainTests $<TARGET_OBJECTS:test_main> $<TARGET_OBJECTS:terrain_tests>)
  target_link_libraries(TerrainTests PRIVATE carver)
  add_test(NAME TerrainTests COMMAND TerrainTests)
  add_executable(WorldLightingTests $<TARGET_OBJECTS:test_main> $<TARGET_OBJECTS:lighting_tests>)
  target_link_libraries(WorldLightingTests PRIVATE carver)
  add_executable(GameplayTests $<TARGET_OBJECTS:test_main> $<TARGET_OBJECTS:gameplay_tests>)
  target_link_libraries(GameplayTests PRIVATE engine)
  add_test(NAME GameplayTests COMMAND GameplayTests)
endif()
