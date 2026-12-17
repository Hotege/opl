#!/usr/bin/env bash
set -euo pipefail

# This script lives in <root>/projects, so the project root is one level up
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

ARCH=""
CLEAN=0
CMAKE_ARGS=()

usage() {
    echo
    echo "Usage: ./projects/cmake.sh [x64|x86|arm64] [clean] [-DNAME=VALUE ...]"
    echo
    echo "  x64 | x86 | arm64   Target architecture, default: host architecture"
    echo "  clean               Delete the build directory before configuring"
    echo "  -DNAME=VALUE        Extra CMake cache variable, can be repeated"
    echo "  -h, --help          Show this help"
    echo
    echo "Examples:"
    echo "  ./projects/cmake.sh"
    echo "  ./projects/cmake.sh x86"
    echo "  ./projects/cmake.sh clean -DBUILD_TESTING=OFF"
    echo
}

die() {
    echo "[ERROR] $*" >&2
    exit 1
}

host_arch() {
    case "$(uname -m)" in
        x86_64|amd64)        echo x64 ;;
        i386|i486|i586|i686) echo x86 ;;
        aarch64|arm64)       echo arm64 ;;
        *)                   echo x64 ;;
    esac
}

# Map architecture names to compiler targeting
configure_arch() {
    ARCH_CFLAGS=""
    case "$1" in
        x64)   ;;
        x86)   ARCH_CFLAGS="-m32" ;;
        arm64) ;;
    esac
}

find_cmake() {
    if command -v cmake >/dev/null 2>&1; then
        CMAKE_EXE="$(command -v cmake)"
        return 0
    fi
    die "CMake not found. Install CMake and make sure it is in PATH."
}

find_compiler() {
    if [ -n "${CC:-}" ] && [ -n "${CXX:-}" ]; then
        CC_EXE="${CC}"
        CXX_EXE="${CXX}"
    elif command -v gcc >/dev/null 2>&1 && command -v g++ >/dev/null 2>&1; then
        CC_EXE="gcc"
        CXX_EXE="g++"
    elif command -v clang >/dev/null 2>&1 && command -v clang++ >/dev/null 2>&1; then
        CC_EXE="clang"
        CXX_EXE="clang++"
    else
        die "No C/C++ compiler found. Install gcc/g++ or clang/clang++, or set CC and CXX."
    fi
}

parse_args() {
    HOST_ARCH="$(host_arch)"
    while [ $# -gt 0 ]; do
        case "$1" in
            -h|--help)
                usage
                exit 0
                ;;
            x64|x86|arm64)
                ARCH="$1"
                shift
                ;;
            clean)
                CLEAN=1
                shift
                ;;
            -D*=*)
                CMAKE_ARGS+=("$1")
                shift
                ;;
            -D|-D=*)
                die "Missing value for \"$1\". Expected -DNAME=VALUE"
                ;;
            *)
                echo "[ERROR] Unknown argument: $1" >&2
                usage >&2
                exit 1
                ;;
        esac
    done
    [ -n "$ARCH" ] || ARCH="$HOST_ARCH"
}

parse_args "$@"

[ -f "$ROOT/CMakeLists.txt" ] || die "CMakeLists.txt not found in \"$ROOT\""

configure_arch "$ARCH"

# Reject malformed -D arguments before touching the build directory
for arg in ${CMAKE_ARGS[@]+"${CMAKE_ARGS[@]}"}; do
    name="${arg#-D}"
    if [ -z "${name%%=*}" ]; then
        die "Missing value for \"$arg\". Expected -DNAME=VALUE"
    fi
done

find_cmake
find_compiler

BUILD_DIR="$ROOT/build/$ARCH"

if [ "$CLEAN" = "1" ] && [ -d "$BUILD_DIR" ]; then
    echo "[INFO] Removing \"$BUILD_DIR\""
    rm -rf "$BUILD_DIR"
    [ -d "$BUILD_DIR" ] && die "Failed to remove \"$BUILD_DIR\". Close any program that is using it and retry."
fi

# Use Ninja when available and the user did not force a generator, otherwise Unix Makefiles
GENERATOR="Unix Makefiles"
if [ -z "${OPL_GENERATOR:-}" ] && command -v ninja >/dev/null 2>&1; then
    GENERATOR="Ninja"
fi

echo "[INFO] Source    : \"$ROOT\""
echo "[INFO] Build dir : \"$BUILD_DIR\""
echo "[INFO] Generator : $GENERATOR - $ARCH"
echo "[INFO] Compiler  : $CC_EXE / $CXX_EXE"
echo "[INFO] CMake     : \"$CMAKE_EXE\""
echo

CMAKE_EXTRA_ARGS=()
# Prefer Ninja Multi-Config so that --config works the same as with Visual Studio
if [ "$GENERATOR" = "Ninja" ] && "$CMAKE_EXE" --help 2>/dev/null | grep -q "Ninja Multi-Config"; then
    GENERATOR="Ninja Multi-Config"
elif [ "$GENERATOR" = "Unix Makefiles" ]; then
    CMAKE_EXTRA_ARGS+=("-DCMAKE_BUILD_TYPE=Debug")
fi

if [ -n "$ARCH_CFLAGS" ]; then
    CMAKE_EXTRA_ARGS+=("-DCMAKE_C_FLAGS=$ARCH_CFLAGS" "-DCMAKE_CXX_FLAGS=$ARCH_CFLAGS")
fi

if "$CMAKE_EXE" -S "$ROOT" -B "$BUILD_DIR" -G "$GENERATOR" \
    -DCMAKE_C_COMPILER="$CC_EXE" -DCMAKE_CXX_COMPILER="$CXX_EXE" \
    "${CMAKE_EXTRA_ARGS[@]}" "${CMAKE_ARGS[@]}"
then
    echo
    echo "[INFO] Configure succeeded."
else
    echo
    die "Configure failed. If the generator or toolchain has changed, retry with \"clean\"."
fi

