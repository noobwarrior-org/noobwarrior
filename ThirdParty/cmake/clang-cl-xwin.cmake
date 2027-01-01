# Cross-compile Windows MSVC targets (Hook, LocalRcc, Injector) on Linux using
# clang-cl + lld-link and an xwin (--use-winsysroot-style) CRT/SDK sysroot.
#
# Required cache variables:
#   -DXWIN_SYSROOT=/abs/path/to/xwin/sysroot
# Optional cache variables:
#   -DXWIN_ARCH=x86_64   (default; or x86)

set(CMAKE_SYSTEM_NAME Windows)

set(XWIN_ARCH "${XWIN_ARCH}" CACHE STRING "Target architecture (x86 or x86_64)")
set(XWIN_SYSROOT "${XWIN_SYSROOT}" CACHE PATH "Path to xwin --use-winsysroot-style sysroot")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES XWIN_SYSROOT XWIN_ARCH)

if (NOT DEFINED XWIN_ARCH OR XWIN_ARCH STREQUAL "")
    set(XWIN_ARCH "x86_64")
endif()

if (XWIN_ARCH STREQUAL "x86")
    set(CMAKE_SYSTEM_PROCESSOR x86)
    set(_xwin_triple "i386-pc-windows-msvc")
    set(_xwin_lld_machine "X86")
elseif (XWIN_ARCH STREQUAL "x86_64")
    set(CMAKE_SYSTEM_PROCESSOR AMD64)
    set(_xwin_triple "x86_64-pc-windows-msvc")
    set(_xwin_lld_machine "X64")
else()
    message(FATAL_ERROR "Unsupported XWIN_ARCH: ${XWIN_ARCH} (expected x86 or x86_64)")
endif()

if (NOT DEFINED XWIN_SYSROOT OR NOT EXISTS "${XWIN_SYSROOT}")
    message(FATAL_ERROR "XWIN_SYSROOT must point to an xwin --use-winsysroot-style directory")
endif()

set(CMAKE_C_COMPILER clang-cl)
set(CMAKE_CXX_COMPILER clang-cl)
set(CMAKE_LINKER lld-link)
set(CMAKE_AR llvm-lib)
set(CMAKE_RC_COMPILER llvm-rc)

set(CMAKE_C_COMPILER_TARGET ${_xwin_triple})
set(CMAKE_CXX_COMPILER_TARGET ${_xwin_triple})

# Use the release static CRT by default (xwin does not splat debug CRTs unless requested,
# and Hook/LocalRcc/Injector all link MultiThreaded / LIBCMT).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded" CACHE STRING "" FORCE)

# clang-cl takes `/winsysroot <dir>` (space-separated), while lld-link takes `/winsysroot:<dir>`.
set(_xwin_compile_flags "--target=${_xwin_triple} /winsysroot \"${XWIN_SYSROOT}\" -Wno-unused-command-line-argument")
set(CMAKE_C_FLAGS_INIT "${_xwin_compile_flags}")
set(CMAKE_CXX_FLAGS_INIT "${_xwin_compile_flags}")

set(_xwin_link_flags "\"/winsysroot:${XWIN_SYSROOT}\" /machine:${_xwin_lld_machine}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "${_xwin_link_flags}")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "${_xwin_link_flags}")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "${_xwin_link_flags}")

set(CMAKE_FIND_ROOT_PATH "${XWIN_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
