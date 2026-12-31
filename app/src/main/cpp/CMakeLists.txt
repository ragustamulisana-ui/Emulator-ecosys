cmake_minimum_required(VERSION 3.22.1)
project(myengine LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Enforce ARM64 target for Helio P35 / PowerVR GE8320 baseline
if(NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(WARNING "myengine is optimized exclusively for arm64-v8a (current: ${ANDROID_ABI})")
endif()

set(THIRD_PARTY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party")

# ------------------------------------------------------------------------------
# Prebuilt LuaJIT 2.1 (static library provided by CI/CD)
# Expected layout:
#   third_party/luajit/include/{lua.h,luajit.h,lauxlib.h,lualib.h}
#   third_party/luajit/arm64-v8a/libluajit.a
# ------------------------------------------------------------------------------
set(LUAJIT_LIB_PATH "${THIRD_PARTY_DIR}/luajit/${ANDROID_ABI}/libluajit.a")
if(NOT EXISTS "${LUAJIT_LIB_PATH}")
    message(FATAL_ERROR
        "Missing prebuilt LuaJIT 2.1 static library at: ${LUAJIT_LIB_PATH}\n"
        "See src/main/cpp/THIRD_PARTY_SETUP.md for CI/CD cross-compilation steps."
    )
endif()

add_library(luajit STATIC IMPORTED GLOBAL)
set_target_properties(luajit PROPERTIES
    IMPORTED_LOCATION "${LUAJIT_LIB_PATH}"
    INTERFACE_INCLUDE_DIRECTORIES "${THIRD_PARTY_DIR}/luajit/include"
)

# ------------------------------------------------------------------------------
# LZ4 fast per-asset decompressor (single C source pair)
# ------------------------------------------------------------------------------
set(LZ4_SOURCES)
if(EXISTS "${THIRD_PARTY_DIR}/lz4/lz4.c")
    list(APPEND LZ4_SOURCES "${THIRD_PARTY_DIR}/lz4/lz4.c")
else()
    message(FATAL_ERROR
        "Missing third_party/lz4/lz4.c (and lz4.h). "
        "See src/main/cpp/THIRD_PARTY_SETUP.md."
    )
endif()

# ------------------------------------------------------------------------------
# Core Shared Engine Library: libmyengine.so
# ------------------------------------------------------------------------------
add_library(myengine SHARED
    core/myrom_vfs.cpp
    core/engine_core.cpp
    gfx/ktx_loader.cpp
    gfx/gltf_loader.cpp
    gfx/font_atlas.cpp
    gfx/gl_renderer.cpp
    audio/audio_engine.cpp
    phys/phys_world.cpp
    script/luajit_bridge.cpp
    jni/jni_bridge.cpp
    ${LZ4_SOURCES}
)

target_include_directories(myengine PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${THIRD_PARTY_DIR}/luajit/include"
    "${THIRD_PARTY_DIR}/cgltf"
    "${THIRD_PARTY_DIR}/miniaudio"
    "${THIRD_PARTY_DIR}/stb"
    "${THIRD_PARTY_DIR}/lz4"
)

target_compile_definitions(myengine PRIVATE
    GL_GLEXT_PROTOTYPES=1
    EGL_EGLEXT_PROTOTYPES=1
    CGLTF_IMPLEMENTATION=1
    MA_NO_JACK=1
    MA_NO_PULSEAUDIO=1
    MA_NO_ALSA=1
    MA_NO_OSS=1
    MA_NO_WINMM=1
    MA_NO_DSOUND=1
    MA_NO_WASAPI=1
    MA_NO_COREAUDIO=1
    MA_NO_SNDIO=1
    MA_NO_AUDIO4=1
    MA_NO_GENERATION=1
    MA_ENABLE_OPENSL=1
    MA_ENABLE_AAUDIO=1
    STB_IMAGE_IMPLEMENTATION=1
    MYENGINE_USE_MMAP=0
)

# PowerVR GE8320 / Cortex-A53 tuning + LuaJIT symbol preservation
target_compile_options(myengine PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-std=c++20 -fno-rtti -fno-exceptions>
    -O3
    -ffast-math
    -ftree-vectorize
    -fvisibility=hidden
    -fvisibility-inlines-hidden
    -Wall
    -Wextra
    -Wno-unused-parameter
    -Wno-missing-field-initializers
)

# Export LuaJIT FFI symbols with --export-dynamic so ffi.C resolves cleanly
target_link_options(myengine PRIVATE
    "-Wl,--export-dynamic"
    "-Wl,--gc-sections"
    "-Wl,-z,max-page-size=16384"
)

find_library(ANDROID_LIB android REQUIRED)
find_library(LOG_LIB log REQUIRED)
find_library(EGL_LIB EGL REQUIRED)
find_library(GLES3_LIB GLESv3 REQUIRED)
find_library(OPENSLES_LIB OpenSLES REQUIRED)
find_library(AAUDIO_LIB aaudio)
find_library(DL_LIB dl REQUIRED)
find_library(M_LIB m REQUIRED)

target_link_libraries(myengine PRIVATE
    luajit
    ${ANDROID_LIB}
    ${LOG_LIB}
    ${EGL_LIB}
    ${GLES3_LIB}
    ${OPENSLES_LIB}
    ${DL_LIB}
    ${M_LIB}
)

if(AAUDIO_LIB)
    target_link_libraries(myengine PRIVATE ${AAUDIO_LIB})
endif()
