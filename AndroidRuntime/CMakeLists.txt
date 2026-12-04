if (NOT WIN32 OR NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(STATUS "NoobWarrior.AndroidRuntime needs 64-bit Windows Clang (sysv_abi); skipping")
    return()
endif()

enable_language(ASM)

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

add_executable(NoobWarrior.AndroidRuntime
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
    Source/Variadic.S
    Source/Resources.rc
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
    set_target_properties(NoobWarrior.AndroidRuntime PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/QtGui")
endif()
target_compile_features(NoobWarrior.AndroidRuntime PRIVATE cxx_std_23)
target_include_directories(NoobWarrior.AndroidRuntime PRIVATE "${NOOBWARRIOR_VULKAN_INCLUDE_DIR}")
target_link_options(NoobWarrior.AndroidRuntime PRIVATE -municode)
target_link_libraries(NoobWarrior.AndroidRuntime PRIVATE synchronization bcrypt ws2_32 iphlpapi winmm winhttp mfplat mfuuid wmcodecdspuuid d3d11 ole32 SDL3::SDL3-static)
target_compile_options(NoobWarrior.AndroidRuntime PRIVATE $<$<CONFIG:Debug>:-O2>)

# Generators for Source/Graphics/*Thunks.generated.cpp. They build only when named.
foreach(api Vulkan Gles)
    add_executable(NoobWarrior.Generate${api}Thunks EXCLUDE_FROM_ALL Tools/Generate${api}Thunks.cpp)
    target_compile_features(NoobWarrior.Generate${api}Thunks PRIVATE cxx_std_23)
endforeach()
