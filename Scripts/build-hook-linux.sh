#!/usr/bin/env bash
set -euo pipefail

# Cross-compile the Windows MSVC Hook, LocalRcc, LuauCompile, and Injector targets
# natively on Linux using clang-cl + lld-link + xwin (no Wine required).

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
XWIN_VERSION="0.10.0"
XWIN_DIR="${ROOT_DIR}/.cache/xwin"
XWIN_BIN="${XWIN_DIR}/bin/xwin"
XWIN_SYSROOT="${XWIN_DIR}/sysroot"
TOOLCHAIN="${ROOT_DIR}/ThirdParty/cmake/clang-cl-xwin.cmake"
INSTALL_DIR="${ROOT_DIR}/build/QtGui"
BUILD_TYPE="Release"
DO_INSTALL=1

usage() {
    cat <<EOF
Usage: $0 [--debug] [--no-install] [--install-dir <dir>]

Cross-compiles all Windows hook and injector binaries on Linux via clang-cl + xwin:
  - build-hook-x64-0749 (noobhook_x86-64.dll, noobhook_x86-64_injector.exe,
                         noobhook_x86-64_localrcc.dll, noobhook_x86-64_localrcc_0749.dll)
  - build-hook-x64-0574 (noobhook_x86-64_localrcc_0574.dll)
  - build-hook-x86      (noobhook_x86.dll, noobhook_x86_injector.exe,
                         noobhook_x86_luau_0463.dll, noobhook_x86_luau_0574.dll)

By default, copies built binaries into build/QtGui/.
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --debug)
            BUILD_TYPE="Debug"
            shift
            ;;
        --no-install)
            DO_INSTALL=0
            shift
            ;;
        --install-dir)
            INSTALL_DIR="$2"
            shift 2
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            usage >&2
            exit 1
            ;;
    esac
done

for tool in clang-cl lld-link llvm-lib llvm-rc cmake ninja; do
    if ! command -v "${tool}" >/dev/null 2>&1; then
        echo "Missing required tool: ${tool}" >&2
        exit 1
    fi
done

if [[ ! -x "${XWIN_BIN}" ]]; then
    echo "Downloading xwin ${XWIN_VERSION}..."
    mkdir -p "${XWIN_DIR}/bin"
    archive="${XWIN_DIR}/xwin-${XWIN_VERSION}.tar.gz"
    curl -fsSL "https://github.com/Jake-Shadle/xwin/releases/download/${XWIN_VERSION}/xwin-${XWIN_VERSION}-x86_64-unknown-linux-musl.tar.gz" \
        -o "${archive}"
    tar -xzf "${archive}" --strip-components=1 -C "${XWIN_DIR}/bin" \
        "xwin-${XWIN_VERSION}-x86_64-unknown-linux-musl/xwin"
    rm -f "${archive}"
fi

if [[ ! -d "${XWIN_SYSROOT}/VC" ]]; then
    echo "Downloading and splatting MSVC CRT + Windows SDK into ${XWIN_SYSROOT}..."
    "${XWIN_BIN}" --accept-license --cache-dir "${XWIN_DIR}/dl" \
        --arch x86,x86_64 splat --use-winsysroot-style --preserve-ms-arch-notation \
        --output "${XWIN_SYSROOT}"
    for crt_dir in "${XWIN_SYSROOT}"/VC/Tools/MSVC/*/lib/x64 "${XWIN_SYSROOT}"/VC/Tools/MSVC/*/lib/x86; do
        if [[ -f "${crt_dir}/libcpmt.lib" && ! -e "${crt_dir}/LIBCPMT.lib" ]]; then
            ln -s libcpmt.lib "${crt_dir}/LIBCPMT.lib"
        fi
    done
fi

configure_and_build() {
    local build_dir="$1"
    local arch="$2"
    local luau_ver="$3"
    local build_injector="$4"

    echo "=== Configuring ${build_dir} (${arch}, LocalRcc ${luau_ver}) ==="
    cmake -S "${ROOT_DIR}" -B "${ROOT_DIR}/${build_dir}" -G Ninja \
        -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
        -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN}" \
        -DXWIN_SYSROOT="${XWIN_SYSROOT}" \
        -DXWIN_ARCH="${arch}" \
        -DNOOBWARRIOR_TARGET_CORE=OFF \
        -DNOOBWARRIOR_TARGET_NOGUI=OFF \
        -DNOOBWARRIOR_TARGET_QTGUI=OFF \
        -DNOOBWARRIOR_TARGET_UNITTEST=OFF \
        -DNOOBWARRIOR_TARGET_ANDROIDRUNTIME=OFF \
        -DNOOBWARRIOR_TARGET_ROBLOX_GENERATOR=OFF \
        -DNOOBWARRIOR_TARGET_HOOK=ON \
        -DNOOBWARRIOR_TARGET_INJECTOR="${build_injector}" \
        -DNOOBWARRIOR_LOCALRCC_LUAU_VERSION="${luau_ver}"

    echo "=== Building ${build_dir} ==="
    cmake --build "${ROOT_DIR}/${build_dir}" -j"$(nproc)"
}

configure_and_build "build-hook-x64-0749" "x86_64" "0.749" "ON"
configure_and_build "build-hook-x64-0574" "x86_64" "0.574" "OFF"
configure_and_build "build-hook-x86"      "x86"    "0.749" "ON"

if [[ "${DO_INSTALL}" -eq 1 ]]; then
    mkdir -p "${INSTALL_DIR}"
    echo "=== Copying hook binaries to ${INSTALL_DIR} ==="
    find "${ROOT_DIR}/build-hook-x64-0749/Hook" "${ROOT_DIR}/build-hook-x64-0749/Injector" \
        -type f \( -name 'noobhook*.dll' -o -name 'noobhook*.exe' \) -exec cp -fv {} "${INSTALL_DIR}/" \;
    find "${ROOT_DIR}/build-hook-x64-0574/Hook" \
        -type f -name 'noobhook_x86-64_localrcc_0574.dll' -exec cp -fv {} "${INSTALL_DIR}/" \;
    find "${ROOT_DIR}/build-hook-x86/Hook" "${ROOT_DIR}/build-hook-x86/Injector" \
        -type f \( -name 'noobhook*.dll' -o -name 'noobhook*.exe' \) -exec cp -fv {} "${INSTALL_DIR}/" \;
fi

echo "Done."
