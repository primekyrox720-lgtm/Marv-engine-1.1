cmake_minimum_required(VERSION 3.22)
project(MarvEngine LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

include(FetchContent)
set(FETCHCONTENT_QUIET ON)

# --- Dependances (telechargees automatiquement) -----------------------------
FetchContent_Declare(cgltf GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git GIT_TAG v1.15 GIT_SHALLOW TRUE)
FetchContent_Declare(meshoptimizer GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git GIT_TAG v1.3 GIT_SHALLOW TRUE)
FetchContent_Declare(basisu GIT_REPOSITORY https://github.com/BinomialLLC/basis_universal.git GIT_TAG v2_50 GIT_SHALLOW TRUE)
FetchContent_Declare(stb GIT_REPOSITORY https://github.com/nothings/stb.git GIT_TAG master GIT_SHALLOW TRUE)
FetchContent_Declare(miniaudio GIT_REPOSITORY https://github.com/mackron/miniaudio.git GIT_TAG 0.11.26 GIT_SHALLOW TRUE)
FetchContent_Declare(jolt GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git GIT_TAG v5.7.0 GIT_SHALLOW TRUE)
foreach(dep cgltf meshoptimizer basisu stb miniaudio jolt)
    FetchContent_GetProperties(${dep})
    if(NOT ${dep}_POPULATED)
        FetchContent_Populate(${dep})
    endif()
endforeach()

# Jolt Physics (vehicules, personnage, ragdoll)
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(GENERATE_DEBUG_SYMBOLS OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(JPH_USE_VK OFF CACHE BOOL "" FORCE)
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL OFF CACHE BOOL "" FORCE)
add_subdirectory(${jolt_SOURCE_DIR}/Build ${CMAKE_CURRENT_BINARY_DIR}/jolt)

file(GLOB MESHOPT_SOURCES ${meshoptimizer_SOURCE_DIR}/src/*.cpp)
add_library(marv_thirdparty STATIC
    ${MESHOPT_SOURCES}
    ${basisu_SOURCE_DIR}/transcoder/basisu_transcoder.cpp
    ${basisu_SOURCE_DIR}/zstd/zstddeclib.c
)
target_include_directories(marv_thirdparty PUBLIC
    ${cgltf_SOURCE_DIR}
    ${meshoptimizer_SOURCE_DIR}/src
    ${basisu_SOURCE_DIR}/transcoder
    ${basisu_SOURCE_DIR}/zstd
    ${stb_SOURCE_DIR}
    ${miniaudio_SOURCE_DIR}
)
target_compile_definitions(marv_thirdparty PUBLIC BASISD_SUPPORT_KTX2=1 BASISD_SUPPORT_KTX2_ZSTD=1)
target_compile_options(marv_thirdparty PRIVATE -w -O2)

# --- Shaders GLSL -> SPIR-V integre au binaire ------------------------------
file(GLOB GLSLC_HINTS "${ANDROID_NDK}/shader-tools/*")
find_program(GLSLC glslc HINTS ${GLSLC_HINTS} REQUIRED)
set(SHADER_OUT ${CMAKE_CURRENT_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SHADER_OUT})
set(SHADER_INCS "")
foreach(sh static.vert skinned.vert pbr.frag shadow.vert shadow_skinned.vert shadow.frag ui.vert ui.frag)
    set(src ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${sh})
    set(out ${SHADER_OUT}/${sh}.inc)
    add_custom_command(OUTPUT ${out}
        COMMAND ${GLSLC} -O -mfmt=num ${src} -o ${out}
        DEPENDS ${src} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/common.glsl
        COMMENT "glslc ${sh}")
    list(APPEND SHADER_INCS ${out})
endforeach()
add_custom_target(marv_shaders DEPENDS ${SHADER_INCS})

# --- Moteur + jeu -----------------------------------------------------------
add_library(native_app_glue STATIC ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c)
target_include_directories(native_app_glue PUBLIC ${ANDROID_NDK}/sources/android/native_app_glue)

add_library(marv SHARED
    engine/VulkanEngine.cpp
    engine/RenderCapabilitiesVk.cpp
    engine/GltfLoader.cpp
    engine/TextureLoader.cpp
    engine/Animator.cpp
    engine/FileSystem.cpp
    engine/WorldStreamer.cpp
    game/Game.cpp
    game/ParkingMission.cpp
    game/Physics.cpp
    game/Audio.cpp
    game/AndroidMain.cpp
)
add_dependencies(marv marv_shaders)
target_include_directories(marv PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/engine ${SHADER_OUT})
target_compile_definitions(marv PRIVATE VK_USE_PLATFORM_ANDROID_KHR)
set_target_properties(marv PROPERTIES LINK_FLAGS "-u ANativeActivity_onCreate")
target_link_libraries(marv marv_thirdparty Jolt native_app_glue android log vulkan OpenSLES aaudio)
