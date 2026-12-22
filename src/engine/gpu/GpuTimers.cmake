# SDL 3.4.16 has no public timestamp commands. Keep the narrow extension in
# the same translation unit as the pinned Vulkan backend. This also works
# when FetchContent shares a read-only SDL checkout with other projects.
option(CARVER_VULKAN_TIMESTAMPS "Enable SDL Vulkan GPU pass timers" ON)
if(NOT CARVER_VULKAN_TIMESTAMPS OR NOT TARGET SDL3-shared)
  return()
endif()

get_target_property(_sdl_version SDL3-shared SDL_FULL_VERSION)
get_target_property(_sdl_sources SDL3-shared SOURCES)
list(FILTER _sdl_sources INCLUDE REGEX "/src/gpu/vulkan/SDL_gpu_vulkan[.]c$")
list(LENGTH _sdl_sources _sdl_backends)
if(NOT _sdl_version STREQUAL "3.4.16" OR NOT _sdl_backends EQUAL 1)
  message(STATUS "GPU timers unavailable for this SDL build")
  return()
endif()

get_filename_component(_sdl_vk_dir "${_sdl_sources}" DIRECTORY)
set_source_files_properties("${_sdl_sources}" TARGET_DIRECTORY SDL3-shared PROPERTIES HEADER_FILE_ONLY TRUE)
set(_carver_vk "${CMAKE_CURRENT_LIST_DIR}/GpuTimersVulkan.c")
set_source_files_properties("${_carver_vk}" TARGET_DIRECTORY SDL3-shared PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE)
set_property(SOURCE "${_carver_vk}" TARGET_DIRECTORY SDL3-shared APPEND PROPERTY INCLUDE_DIRECTORIES "${_sdl_vk_dir}")
target_sources(SDL3-shared PRIVATE "${_carver_vk}")
