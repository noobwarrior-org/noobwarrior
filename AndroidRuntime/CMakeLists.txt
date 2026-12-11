set(NOOBWARRIOR_ANDROID_WINDOWS OFF)
set(NOOBWARRIOR_ANDROID_MACOS OFF)
if (WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(NOOBWARRIOR_ANDROID_WINDOWS ON)
elseif (APPLE AND (CMAKE_OSX_ARCHITECTURES STREQUAL "arm64" OR (NOT CMAKE_OSX_ARCHITECTURES AND CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")))
    set(NOOBWARRIOR_ANDROID_MACOS ON)
elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64")
    set(NOOBWARRIOR_ANDROID_LINUX ON)
else()
    message(STATUS "Skipping AndroidRuntime on unsupported host")
    return()
endif()

enable_language(ASM)

if (NOOBWARRIOR_ANDROID_LINUX)
    find_package(SDL3 3.4 CONFIG QUIET)
endif()
if (NOT NOOBWARRIOR_ANDROID_LINUX OR NOT TARGET SDL3::SDL3)
    CPMAddPackage(
        NAME SDL3
        GIT_REPOSITORY "https://github.com/libsdl-org/SDL.git"
        GIT_TAG "release-3.4.14"
        OPTIONS
        "SDL_SHARED OFF"
        "SDL_STATIC ON"
        "SDL_TEST_LIBRARY OFF"
        "SDL_TESTS OFF"
        "SDL_EXAMPLES OFF"
    )
endif()

if (NOOBWARRIOR_ANDROID_MACOS)
    set(_noobwarrior_vulkan_sdk_default "$ENV{VULKAN_SDK}")
    if (NOT _noobwarrior_vulkan_sdk_default)
        file(GLOB _noobwarrior_vulkan_sdks "$ENV{HOME}/VulkanSDK/*/macOS")
        if (_noobwarrior_vulkan_sdks)
            list(SORT _noobwarrior_vulkan_sdks COMPARE NATURAL ORDER DESCENDING)
            list(GET _noobwarrior_vulkan_sdks 0 _noobwarrior_vulkan_sdk_default)
        endif()
    endif()
    set(NOOBWARRIOR_VULKAN_SDK "${_noobwarrior_vulkan_sdk_default}" CACHE PATH
        "LunarG Vulkan SDK macOS directory providing the loader and the KosmicKrisp driver")
    if (EXISTS "${NOOBWARRIOR_VULKAN_SDK}/include/vulkan/vulkan_core.h")
        set(NOOBWARRIOR_VULKAN_INCLUDE_DIR "${NOOBWARRIOR_VULKAN_SDK}/include" CACHE PATH "" FORCE)
    endif()
endif()

find_path(NOOBWARRIOR_VULKAN_INCLUDE_DIR vulkan/vulkan_core.h)
if (NOT NOOBWARRIOR_VULKAN_INCLUDE_DIR)
    CPMAddPackage(
        NAME VulkanHeaders
        GIT_REPOSITORY "https://github.com/KhronosGroup/Vulkan-Headers.git"
        GIT_TAG "v1.4.357"
        DOWNLOAD_ONLY YES
    )
    set(NOOBWARRIOR_VULKAN_INCLUDE_DIR "${VulkanHeaders_SOURCE_DIR}/include")
endif()

set(NOOBWARRIOR_ANDROID_PLATFORM_SOURCES)
if (NOOBWARRIOR_ANDROID_WINDOWS)
    list(APPEND NOOBWARRIOR_ANDROID_PLATFORM_SOURCES Source/Variadic.S Source/Resources.rc)
elseif (NOOBWARRIOR_ANDROID_LINUX)
    list(APPEND NOOBWARRIOR_ANDROID_PLATFORM_SOURCES Source/Variadic.S)
else()
    list(APPEND NOOBWARRIOR_ANDROID_PLATFORM_SOURCES Source/VariadicArm64.S)
endif()

add_executable(NoobWarrior.AndroidRuntime
    ${NOOBWARRIOR_ANDROID_PLATFORM_SOURCES}
    Source/Main.cpp
    Source/Runtime.cpp
    Source/ElfImage.cpp
    Source/Jni.cpp
    Source/Startup.cpp
    Source/Patches.cpp
    Source/Input.cpp
    Source/Window.cpp
    Source/Audio.cpp
    Source/GameLaunch.cpp
    Source/Permissions.cpp
    Source/Graphics/Gles.cpp
    Source/Graphics/GlesThunks.generated.cpp
    Source/Graphics/Vulkan.cpp
    Source/Graphics/Etc1.cpp
    Source/Graphics/VulkanThunks.generated.cpp
    Source/Bionic/Fd.cpp
    Source/Bionic/Files.cpp
    Source/Bionic/Libc.cpp
    Source/Bionic/Math.cpp
    Source/Bionic/Net.cpp
    Source/Bionic/AAudio.cpp
    Source/Bionic/Media.cpp
    Source/Bionic/Ndk.cpp
    Source/Bionic/Pthread.cpp
    Source/Bionic/Stdio.cpp
)
set_target_properties(NoobWarrior.AndroidRuntime PROPERTIES OUTPUT_NAME "noobwarrior-android")
if (TARGET NoobWarrior.QtGui)
    if (NOOBWARRIOR_ANDROID_LINUX)
        add_dependencies(NoobWarrior.QtGui NoobWarrior.AndroidRuntime)
    endif()
    set_target_properties(NoobWarrior.AndroidRuntime PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/QtGui")
endif()
target_compile_features(NoobWarrior.AndroidRuntime PRIVATE cxx_std_23)
target_include_directories(NoobWarrior.AndroidRuntime PRIVATE "${NOOBWARRIOR_VULKAN_INCLUDE_DIR}")
if (NOOBWARRIOR_ANDROID_WINDOWS)
    target_link_options(NoobWarrior.AndroidRuntime PRIVATE -municode)
    target_link_libraries(NoobWarrior.AndroidRuntime PRIVATE synchronization bcrypt ws2_32 iphlpapi winmm winhttp mfplat mfuuid wmcodecdspuuid d3d11 ole32 SDL3::SDL3-static)
elseif (NOOBWARRIOR_ANDROID_LINUX)
    target_link_libraries(NoobWarrior.AndroidRuntime PRIVATE SDL3::SDL3 ${CMAKE_DL_LIBS})
else()
    target_link_libraries(NoobWarrior.AndroidRuntime PRIVATE SDL3::SDL3-static "-framework VideoToolbox"
                          "-framework CoreMedia" "-framework CoreVideo" "-framework AudioToolbox" "-framework CoreFoundation" "-framework CoreGraphics")
    set(_noobwarrior_runtime_dir "$<TARGET_FILE_DIR:NoobWarrior.AndroidRuntime>")
    if (EXISTS "${NOOBWARRIOR_VULKAN_SDK}/lib/libvulkan.1.dylib" AND
        EXISTS "${NOOBWARRIOR_VULKAN_SDK}/lib/libvulkan_kosmickrisp.dylib")
        file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/kosmickrisp_icd.json"
             "{\n    \"file_format_version\": \"1.0.0\",\n    \"ICD\": {\n        \"library_path\": \"./libvulkan_kosmickrisp.dylib\",\n        \"api_version\": \"1.4.0\"\n    }\n}\n")
        add_custom_command(TARGET NoobWarrior.AndroidRuntime POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${NOOBWARRIOR_VULKAN_SDK}/lib/libvulkan.1.dylib"
                    "${_noobwarrior_runtime_dir}/libvulkan.1.dylib"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${NOOBWARRIOR_VULKAN_SDK}/lib/libvulkan_kosmickrisp.dylib"
                    "${_noobwarrior_runtime_dir}/libvulkan_kosmickrisp.dylib"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_BINARY_DIR}/kosmickrisp_icd.json"
                    "${_noobwarrior_runtime_dir}/kosmickrisp_icd.json"
            VERBATIM)
    else()
        message(WARNING "NoobWarrior.AndroidRuntime: no Vulkan SDK with KosmicKrisp found (set NOOBWARRIOR_VULKAN_SDK); "
                        "the runtime will have no Vulkan driver next to it")
    endif()
endif()
target_compile_options(NoobWarrior.AndroidRuntime PRIVATE $<$<CONFIG:Debug>:-O2>)

# Generators for Source/Graphics/*Thunks.generated.cpp. They build only when named.
foreach(api Vulkan Gles)
    add_executable(NoobWarrior.Generate${api}Thunks EXCLUDE_FROM_ALL Tools/Generate${api}Thunks.cpp)
    target_compile_features(NoobWarrior.Generate${api}Thunks PRIVATE cxx_std_23)
endforeach()
