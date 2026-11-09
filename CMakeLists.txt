cmake_minimum_required(VERSION 3.28)

# Derive the version (RNDR_VERSION / RNDR_VERSION_FULL) from the latest git tag before project().
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/version.cmake)

project(RNDR VERSION ${RNDR_VERSION} LANGUAGES CXX C)

# Standard GNU install directory variables (CMAKE_INSTALL_LIBDIR/BINDIR/INCLUDEDIR).
include(GNUInstallDirs)

# Library options
option(RNDR_CANVAS "Enable Canvas API which is a simplified graphics API" ON)
option(RNDR_FORGE "Enable the Forge API, a lower level rendering API that is more powerful but more complicated" OFF)
option(RNDR_FORGE_VALIDATION "Enable the Vulkan validation layer in the Forge API, requires the Vulkan SDK at run time" OFF)
option(RNDR_FORGE_VULKAN_1_1 "Build Forge on Vulkan 1.1 and the extensions that became 1.2 and 1.3, for MoltenVK and older drivers" OFF)
option(RNDR_HARDENING "Enable hardened mode" ON)
option(RNDR_BUILD_TESTS "Build tests" ON)
option(RNDR_BUILD_SAMPLES "Builds sample executables" ON)
option(RNDR_FORGE_PRACTICE "Build the Forge practice samples in samples/forge-practice, one executable per step" OFF)
option(RNDR_ASSIMP "Enable Assimp dependency for mesh/model loading" ON)
option(RNDR_KTX "Enable KTX-Software dependency for KTX texture loading" ON)
option(RNDR_SHARED_LIBS "Build rndr (and opal) as shared libraries" OFF)
option(RNDR_AUDIO "Enable the audio system: clips, streams, a software mixer, and a WASAPI device on Windows or an AAudio one on Android" ON)

# rndr and opal key their static-vs-shared choice off the standard BUILD_SHARED_LIBS variable;
# RNDR_SHARED_LIBS is the project-facing knob that drives it.
set(BUILD_SHARED_LIBS ${RNDR_SHARED_LIBS})

# Canvas is WGL-bound (src/canvas/context.cpp), so it builds on neither Linux nor Android; Forge is the
# rendering path on both. The audio device is WASAPI on Windows and AAudio on Android, with none on Linux yet.
# The NDK toolchain leaves UNIX true, so ANDROID is checked first everywhere UNIX is.
if (ANDROID)
    if (RNDR_CANVAS)
        message(STATUS "RNDR_CANVAS is not supported on Android, forcing it OFF")
        set(RNDR_CANVAS OFF)
    endif ()
    # ASan on Android goes through wrap.sh and a runtime copied into the APK, and HWASan is the
    # sanitizer arm64 supports; neither is wired up. Off before dependencies.cmake hands it to Opal.
    if (RNDR_HARDENING)
        message(STATUS "RNDR_HARDENING is not supported on Android, forcing it OFF")
        set(RNDR_HARDENING OFF)
    endif ()
elseif (UNIX)
    if (RNDR_CANVAS)
        message(STATUS "RNDR_CANVAS is not supported on Linux, forcing it OFF")
        set(RNDR_CANVAS OFF)
    endif ()
    if (RNDR_AUDIO)
        message(STATUS "RNDR_AUDIO is not supported on Linux, forcing it OFF")
        set(RNDR_AUDIO OFF)
    endif ()
endif ()

# Slang ships no Android build, so there shaders are compiled on the host and loaded as SPIR-V. Not an
# option: whether the compiler exists is decided by the platform, and Canvas cannot run without it.
if (ANDROID)
    set(RNDR_SHADER_COMPILER OFF)
else ()
    set(RNDR_SHADER_COMPILER ON)
endif ()
if (RNDR_CANVAS AND NOT RNDR_SHADER_COMPILER)
    message(FATAL_ERROR "RNDR_CANVAS compiles its shaders at run time and needs the Slang compiler, which this platform does not have")
endif ()

message(STATUS "RNDR_FORGE ${RNDR_FORGE}")
message(STATUS "RNDR_FORGE_VALIDATION ${RNDR_FORGE_VALIDATION}")
message(STATUS "RNDR_FORGE_VULKAN_1_1 ${RNDR_FORGE_VULKAN_1_1}")
message(STATUS "RNDR_CANVAS ${RNDR_CANVAS}")
message(STATUS "RNDR_BUILD_TESTS ${RNDR_BUILD_TESTS}")
message(STATUS "RNDR_HARDENING ${RNDR_HARDENING}")
message(STATUS "RNDR_BUILD_SAMPLES ${RNDR_BUILD_SAMPLES}")
message(STATUS "RNDR_ASSIMP ${RNDR_ASSIMP}")
message(STATUS "RNDR_KTX ${RNDR_KTX}")
message(STATUS "RNDR_SHARED_LIBS ${RNDR_SHARED_LIBS}")
message(STATUS "RNDR_AUDIO ${RNDR_AUDIO}")
message(STATUS "RNDR_SHADER_COMPILER ${RNDR_SHADER_COMPILER}")

## C++ language configuration boilerplate, hide symbols by default
if (NOT DEFINED CMAKE_CXX_VISIBILITY_PRESET AND NOT DEFINED CMAKE_VISIBILITY_INLINES_HIDDEN)
    set(CMAKE_CXX_VISIBILITY_PRESET hidden)
    set(CMAKE_VISIBILITY_INLINES_HIDDEN YES)
endif ()

# Setup compiler warnings and options
message(STATUS "Compiler: ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
include(cmake/compiler-warnings.cmake)
include(cmake/compiler-options.cmake)
add_library(rndr_warnings INTERFACE)
add_library(rndr_options INTERFACE)
rndr_setup_compiler_warnings(rndr_warnings)
rndr_setup_compiler_options(rndr_options)

# Setup sanitizer options
include(cmake/sanitizers.cmake)
if (${RNDR_HARDENING})
    rndr_setup_sanitizers(rndr_options)
endif ()

include(cmake/dependencies.cmake)
include(cmake/shaders.cmake)

if (${RNDR_FORGE})
    # The SDK is not a build dependency (headers, volk, VMA and SPIRV-Reflect all come in via
    # CPM), but on Windows it is still where the validation layers come from at runtime.
    if (WIN32 AND ${RNDR_FORGE_VALIDATION} AND NOT IS_DIRECTORY $ENV{VULKAN_SDK})
        message(WARNING "Vulkan SDK not detected - the validation layer will not be available at runtime!")
    endif ()
elseif (${RNDR_FORGE_VALIDATION})
    message(WARNING "RNDR_FORGE_VALIDATION has no effect while RNDR_FORGE is OFF!")
endif ()
if (${RNDR_FORGE_VULKAN_1_1} AND NOT ${RNDR_FORGE})
    message(WARNING "RNDR_FORGE_VULKAN_1_1 has no effect while RNDR_FORGE is OFF!")
endif ()

# The compiled library code is here
add_subdirectory(src)

if (${RNDR_BUILD_TESTS})
    set(RNDR_TEST_FILES
            test/base-test.cpp
            test/bitmap-test.cpp
            test/image-decode-test.cpp
            test/camera-test.cpp
            test/frames-per-second-counter-test.cpp
            test/input-test.cpp
            test/window-test.cpp
            test/catch-no-exceptions.cpp
            extern/catch2/src/catch_amalgamated.cpp)
    if (${RNDR_CANVAS})
        list(APPEND RNDR_TEST_FILES
                test/canvas/context-test.cpp
                test/canvas/buffer-test.cpp
                test/canvas/texture-test.cpp
                test/canvas/render-target-test.cpp
                test/canvas/shader-test.cpp
                test/canvas/mesh-test.cpp
                test/canvas/brush-test.cpp
                test/canvas/bitmap-test.cpp
                test/canvas/timestamp-query-test.cpp
                test/canvas/renderer-test.cpp)
    endif ()
    if ((${RNDR_CANVAS} OR ${RNDR_FORGE}) AND RNDR_SHADER_COMPILER)
        list(APPEND RNDR_TEST_FILES test/shader-compiler-test.cpp test/shader-bake-test.cpp)
    endif ()
    if (${RNDR_FORGE})
        list(APPEND RNDR_TEST_FILES
                test/forge/smoke-test.cpp
                test/forge/window-test.cpp)
    endif ()
    if (${RNDR_AUDIO})
        list(APPEND RNDR_TEST_FILES
                test/audio/audio-clip-test.cpp
                test/audio/audio-mixer-test.cpp
                test/audio/audio-stream-test.cpp
                test/audio/audio-system-test.cpp)
    endif ()
    add_executable(rndr-test ${RNDR_TEST_FILES})
    # Catch2's own source, vendored: its warnings are not rndr's to fix.
    set_source_files_properties(extern/catch2/src/catch_amalgamated.cpp PROPERTIES COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>")
    rndr_deploy_runtime(rndr-test)
    target_include_directories(rndr-test PRIVATE src)
    # test/ holds the Catch2 macro replacements the no-exceptions build needs, shared by every suite.
    target_include_directories(rndr-test PRIVATE test)
    # Catch2 leaves Catch::throw_exception undefined under this flag so the binary can supply its own, which
    # test/catch-no-exceptions.cpp does. Without it Catch2 terminates where that function is called.
    target_compile_definitions(rndr-test PRIVATE CATCH_CONFIG_DISABLE_EXCEPTIONS_CUSTOM_HANDLER)
    if (RNDR_FORGE AND RNDR_SHADER_COMPILER AND DEFINED RNDR_SLANGC)
        # The build-time compiler and its options, for the case that checks it agrees with ShaderCompiler.
        list(JOIN RNDR_SLANGC_OPTIONS " " RNDR_SLANGC_OPTIONS_STRING)
        target_compile_definitions(rndr-test PRIVATE RNDR_TEST_SLANGC="${RNDR_SLANGC}"
                RNDR_TEST_SLANGC_OPTIONS="${RNDR_SLANGC_OPTIONS_STRING}")
    endif ()
    # SYSTEM keeps the vendored Catch2 (and glad) headers out of the -Werror surface; GCC and
    # Clang do not report warnings whose location is a system header.
    target_include_directories(rndr-test SYSTEM PRIVATE extern/catch2/include)
    target_include_directories(rndr-test SYSTEM PRIVATE extern/catch2/include/catch2)
    target_include_directories(rndr-test SYSTEM PRIVATE extern/glad/include)
    target_link_libraries(rndr-test rndr)
    target_link_libraries(rndr-test rndr_warnings)
    target_link_libraries(rndr-test rndr_options)
    if (UNIX AND NOT ANDROID)
        # The clipboard cases talk to the X server as a second client, and serve it from a thread.
        find_package(Threads REQUIRED)
        target_link_libraries(rndr-test PkgConfig::RNDR_XCB Threads::Threads)
    endif ()
    enable_testing()
    add_test(NAME all_tests COMMAND rndr-test)
endif ()

if (${RNDR_BUILD_SAMPLES})
    add_library(shared samples/shared/types.hpp samples/shared/example-controller.h samples/shared/example-controller.cpp)
    target_include_directories(shared PUBLIC samples/shared)
    # @formatter:off
    target_compile_definitions(shared PUBLIC RNDR_SAMPLES_SHADERS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/samples/shared/shaders")
    # @formatter:on
    target_link_libraries(shared PUBLIC rndr opal)

    # Both samples render through Canvas, which does not exist in a Linux build.
    if (${RNDR_CANVAS})
        add_executable(window-sample samples/window/window-sample.cpp)
        target_link_libraries(window-sample PUBLIC shared imgui)
        rndr_deploy_runtime(window-sample)

        add_executable(text-rendering-sample samples/text-rendering/text-rendering-sample.cpp)
        target_link_libraries(text-rendering-sample PUBLIC shared imgui)
        rndr_deploy_runtime(text-rendering-sample)
    endif ()

    if (${RNDR_FORGE})
        if (ANDROID)
            # What a NativeActivity loads, rather than an executable, and with its shaders compiled here since the
            # device cannot. samples/android/ packages it.
            add_library(modern-vulkan SHARED samples/modern-vulkan/modern-vulkan.cpp)
            rndr_android_activity(modern-vulkan)
            rndr_compile_shader(modern-vulkan assets/shaders/modern-vulkan.slang main_vertex vertex)
            rndr_compile_shader(modern-vulkan assets/shaders/modern-vulkan.slang main_fragment fragment)
        else ()
            add_executable(modern-vulkan samples/modern-vulkan/modern-vulkan.cpp)
        endif ()
        target_link_libraries(modern-vulkan shared imgui)
        rndr_deploy_runtime(modern-vulkan)

        # Frames in Android hardware buffers - a test card and a clip MediaCodec decodes - imported and drawn through a
        # sampler YCbCr conversion. samples/android/ packages it beside modern-vulkan.
        if (ANDROID)
            add_library(android-video SHARED samples/android-video/android-video.cpp)
            rndr_android_activity(android-video)
            rndr_compile_shader(android-video samples/android-video/android-video.slang main_vertex vertex)
            rndr_compile_shader(android-video samples/android-video/android-video.slang main_fragment fragment)
            target_link_libraries(android-video shared mediandk nativewindow)
        endif ()

        # One still NV12 frame drawn through a sampler YCbCr conversion; desktop only, like the practice samples.
        if (NOT ANDROID)
            add_executable(video-frame samples/video-frame/video-frame.cpp)
            target_link_libraries(video-frame shared)
            rndr_deploy_runtime(video-frame)
        endif ()

        # Exercises, work in progress by design, so off unless asked for and never on Android.
        if (${RNDR_FORGE_PRACTICE} AND NOT ANDROID)
            file(GLOB RNDR_FORGE_PRACTICE_SOURCES CONFIGURE_DEPENDS samples/forge-practice/*.cpp)
            foreach (source ${RNDR_FORGE_PRACTICE_SOURCES})
                get_filename_component(name ${source} NAME_WE)
                add_executable(practice-${name} ${source})
                target_link_libraries(practice-${name} shared imgui)
                target_compile_definitions(practice-${name} PRIVATE
                        RNDR_PRACTICE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/samples/forge-practice")
                set_target_properties(practice-${name} PROPERTIES FOLDER forge-practice)
                rndr_deploy_runtime(practice-${name})
            endforeach ()
        endif ()
    endif ()

    if (${RNDR_AUDIO})
        add_executable(audio-sample samples/audio/audio-sample.cpp)
        target_link_libraries(audio-sample PUBLIC shared)
        rndr_deploy_runtime(audio-sample)
    endif ()

endif ()

