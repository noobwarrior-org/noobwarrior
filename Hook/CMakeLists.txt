if (NOT MSVC)
    return()
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(NOOBWARRIOR_LOCALRCC_LUAU_VERSION "0.749" CACHE STRING
    "Luau compiler version embedded in this LocalRcc sidecar")
set_property(CACHE NOOBWARRIOR_LOCALRCC_LUAU_VERSION PROPERTY STRINGS
    "0.574" "0.749")
if (NOT NOOBWARRIOR_LOCALRCC_LUAU_VERSION STREQUAL "0.574" AND
    NOT NOOBWARRIOR_LOCALRCC_LUAU_VERSION STREQUAL "0.749")
    message(FATAL_ERROR
        "NOOBWARRIOR_LOCALRCC_LUAU_VERSION must be 0.574 or 0.749")
endif()

# Upstream Luau tags normally share the engine's release number, so the sidecar
# downloads the tag named after the Studio it targets. 0.749 is the exception:
# Luau has not tagged it, and every tag new enough to carry that number has
# dropped BytecodeEncoder, the hook this sidecar needs to emit Roblox's permuted
# wire opcodes. The pinned 0.719 upstream Luau tag keeps the hook and emits
# bytecode version 6, which stays inside the accepted range (LBC_VERSION_MIN is
# still 3 upstream). This is an upstream Luau release tag, not Roblox support.
if (NOOBWARRIOR_LOCALRCC_LUAU_VERSION STREQUAL "0.749")
    set(NOOBWARRIOR_LOCALRCC_LUAU_TAG "0.719")
else()
    set(NOOBWARRIOR_LOCALRCC_LUAU_TAG "${NOOBWARRIOR_LOCALRCC_LUAU_VERSION}")
endif()

CPMAddPackage(
    URI "gh:TsudaKageyu/minhook#1e9ad1e"
    OPTIONS "BUILD_SHARED_LIBS OFF"
)

CPMAddPackage(
    URI "gh:ThirteenAG/Hooking.Patterns#460a47b"
)

CPMAddPackage("gh:nlohmann/json#v3.11.3")

if (Hooking.Patterns_ADDED)
    add_library(patterns STATIC ${Hooking.Patterns_SOURCE_DIR}/Hooking.Patterns.cpp)
    set_property(TARGET patterns PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

    target_include_directories(patterns PUBLIC ${Hooking.Patterns_SOURCE_DIR})
else()
    message(FATAL_ERROR "Failed to add Hooking.Patterns package")
endif()

set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)
string(REPLACE "." "" _noobwarrior_luau_tag_suffix "${NOOBWARRIOR_LOCALRCC_LUAU_TAG}")
set(_noobwarrior_luau_package_name luau_tag_${_noobwarrior_luau_tag_suffix})
CPMAddPackage(
    NAME ${_noobwarrior_luau_package_name}
    URL "https://github.com/luau-lang/luau/archive/refs/tags/${NOOBWARRIOR_LOCALRCC_LUAU_TAG}.tar.gz"
    OPTIONS
        "LUAU_BUILD_CLI OFF"
        "LUAU_BUILD_TESTS OFF"
        "LUAU_BUILD_WEB OFF"
        "LUAU_STATIC_CRT ON"
)
set(_noobwarrior_luau_source_var
    "${_noobwarrior_luau_package_name}_SOURCE_DIR")
set(NOOBWARRIOR_LOCALRCC_LUAU_SOURCE_DIR
    "${${_noobwarrior_luau_source_var}}")

CPMAddPackage(
    URI "gh:facebook/zstd#48c0ed7"
    SOURCE_SUBDIR build/cmake
    OPTIONS
        "ZSTD_BUILD_STATIC ON"
        "ZSTD_BUILD_SHARED OFF"
        "ZSTD_BUILD_PROGRAMS OFF"
        "ZSTD_BUILD_TESTS OFF"
)
set_property(TARGET libzstd_static PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

CPMAddPackage(
    NAME xxhash
    URL "https://github.com/Cyan4973/xxHash/archive/refs/tags/v0.8.2.tar.gz"
    DOWNLOAD_ONLY YES
)
if (NOT xxhash_SOURCE_DIR OR NOT EXISTS "${xxhash_SOURCE_DIR}/xxhash.h")
    message(FATAL_ERROR "xxhash CPM fetch failed -- xxhash.h not at ${xxhash_SOURCE_DIR}")
endif()

set(SOURCES
    Hook.cpp
    Hook.h
    Ping.cpp
    Ping.h
 "Patch/RemoveTrustCheck.cpp"  "Patch/FixSettingsKeyMustBeDefined.cpp" "Patch/FixInsertObjects.cpp"  "Patch/RemoveTLSVerification.cpp" "Patch/Patch.cpp" "Patch/Patches.h" "Patch/BypassPlaceIdVerification.cpp" "Patch/RemoveSignatureCheck.cpp" "Patch/AllowLocalRccClients.cpp"   "Patch/ClusterNullDerefGuard.cpp" "Patch/CrashDiagnostics.cpp" "Patch/CsgHeapGuard.cpp" "Patch/UnionRenderUnlock.cpp" "Patch/TrampolineIntegrityBypass.cpp" "Patch/CarryScriptSource.cpp" "Patch/CompileReplicatedScripts.cpp" "LuauCompile/LuauCompile.h" "Patch/MsvcString.h" "SourceCarrier.h" "ScriptExecutor/ScriptExecutor.cpp" "ScriptExecutor/ScriptExecutor.h" "ntdll.h" "ntdll.cpp" "ScriptExecutor/Instance.cpp" "ScriptExecutor/Instance.h")

add_library(NoobWarrior.Hook SHARED ${SOURCES})
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set_target_properties(NoobWarrior.Hook PROPERTIES
        PREFIX ""
        OUTPUT_NAME "noobhook_x86-64"
    )
elseif(CMAKE_SIZEOF_VOID_P EQUAL 4)
    set_target_properties(NoobWarrior.Hook PROPERTIES
        PREFIX ""
        OUTPUT_NAME "noobhook_x86"
    )
else()
    message(FATAL_ERROR "Unknown pointer size: ${CMAKE_SIZEOF_VOID_P}")
endif()
target_include_directories(NoobWarrior.Hook PRIVATE ${xxhash_SOURCE_DIR})
target_link_libraries(NoobWarrior.Hook PRIVATE ws2_32 winhttp crypt32 minhook patterns version nlohmann_json Luau.Compiler libzstd_static dbghelp)
target_compile_features(NoobWarrior.Hook PUBLIC cxx_std_23)

target_link_libraries(NoobWarrior.Hook PRIVATE LIBCMT LIBCPMT)
target_link_options(NoobWarrior.Hook PRIVATE
    /NODEFAULTLIB:MSVCRTD
    /NODEFAULTLIB:MSVCRT
    /NODEFAULTLIB:LIBCMTD
)
set_property(TARGET NoobWarrior.Hook PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_subdirectory(LocalRcc)
add_subdirectory(LuauCompile)
