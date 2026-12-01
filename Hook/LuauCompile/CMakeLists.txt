if (NOT MSVC)
    return()
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(_noob_luau_arch "x86-64")
else()
    set(_noob_luau_arch "x86")
endif()

function(noobwarrior_add_luau_sidecar PROFILE TAG OPCODE_MULTIPLIER EXPECTED_VERSION)
    cmake_parse_arguments(ARG "VECTOR_LIB" "OPTIMIZATION_LEVEL;ENABLE_FLAGS" "COMPILER_REPLACE" ${ARGN})
    string(REPLACE "." "" _id "${PROFILE}")
    set(_package "noob_luau_client_${_id}")

    CPMAddPackage(
        NAME ${_package}
        URL "https://github.com/luau-lang/luau/archive/refs/tags/${TAG}.tar.gz"
        DOWNLOAD_ONLY YES
    )
    set(_src "${${_package}_SOURCE_DIR}")
    if (NOT EXISTS "${_src}/Compiler/src/Compiler.cpp")
        message(FATAL_ERROR "Luau ${TAG} source for client profile ${PROFILE} is missing (${_src})")
    endif()

    file(GLOB _luau_sources CONFIGURE_DEPENDS
        "${_src}/Ast/src/*.cpp"
        "${_src}/Compiler/src/*.cpp")

    if (ARG_COMPILER_REPLACE)
        file(READ "${_src}/Compiler/src/Compiler.cpp" _compiler)
        set(_replace ${ARG_COMPILER_REPLACE})
        while (_replace)
            list(POP_FRONT _replace _old _new)
            string(FIND "${_compiler}" "${_old}" _at)
            if (_at EQUAL -1)
                message(FATAL_ERROR "Luau ${TAG} Compiler.cpp has no '${_old}' for client profile ${PROFILE}")
            endif()
            string(REPLACE "${_old}" "${_new}" _compiler "${_compiler}")
        endwhile()
        set(_patched "${CMAKE_CURRENT_BINARY_DIR}/luau_${_id}/Compiler.cpp")
        file(WRITE "${_patched}" "${_compiler}")
        list(REMOVE_ITEM _luau_sources "${_src}/Compiler/src/Compiler.cpp")
        list(APPEND _luau_sources "${_patched}")
    endif()

    set(_target NoobWarrior.LuauCompile${_id})
    add_library(${_target} SHARED LuauCompile.cpp LuauCompile.h ${_luau_sources})
    set_target_properties(${_target} PROPERTIES
        PREFIX ""
        OUTPUT_NAME "noobhook_${_noob_luau_arch}_luau_${_id}")
    target_include_directories(${_target} PRIVATE
        "${_src}/Common/include"
        "${_src}/Ast/include"
        "${_src}/Compiler/include"
        "${_src}/Compiler/src")

    if (NOT ARG_OPTIMIZATION_LEVEL)
        set(ARG_OPTIMIZATION_LEVEL 1)
    endif()
    target_compile_definitions(${_target} PRIVATE
        NOOB_LUAU_PROFILE="${PROFILE}"
        NOOB_LUAU_OPCODE_MULTIPLIER=${OPCODE_MULTIPLIER}
        NOOB_LUAU_EXPECTED_VERSION=${EXPECTED_VERSION}
        NOOB_LUAU_OPTIMIZATION_LEVEL=${ARG_OPTIMIZATION_LEVEL}
        $<$<BOOL:${ARG_ENABLE_FLAGS}>:NOOB_LUAU_ENABLE_FLAGS="${ARG_ENABLE_FLAGS}">
        $<$<BOOL:${ARG_VECTOR_LIB}>:NOOB_LUAU_VECTOR_LIB>)
    set_property(TARGET ${_target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endfunction()

if (_noob_luau_arch STREQUAL "x86")
    noobwarrior_add_luau_sidecar("0.463" "0.506" 227 1
        ENABLE_FLAGS LuauIfElseExpressionBaseSupport
        COMPILER_REPLACE
            "skipArgs = !(last->is<AstExprCall>() || last->is<AstExprVarargs>())" "skipArgs = false && (last->is<AstExprCall>() || last->is<AstExprVarargs>())"
            "if (isEq && operandIsConstant)" "if (false)"
            "if (func->vararg)" "if (true)"
            "bytecode.emitABC(LOP_PREPVARARGS, uint8_t(self + func->args.size), 0, 0)"
            "bytecode.emitABC(func->vararg ? LOP_PREPVARARGS : LOP_DUPCLOSURE, uint8_t(self + func->args.size), 0, 0)")
    noobwarrior_add_luau_sidecar("0.574" "0.574" 227 3 VECTOR_LIB OPTIMIZATION_LEVEL 2)
endif()
