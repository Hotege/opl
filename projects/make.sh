#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

host_arch() {
    case "$(uname -m)" in
        x86_64|amd64)        echo x64 ;;
        i386|i486|i586|i686) echo x86 ;;
        aarch64|arm64)       echo arm64 ;;
        *)                   echo x64 ;;
    esac
}

ARCH=""
CONFIG="Debug"
JOBS="$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)"
TARGET=""
REBUILD=0

usage() {
    echo
    echo "Usage: ./projects/make.sh [config] [arch] [rebuild] [-t target] [-j N]"
    echo
    echo "  config      Debug | Release | RelWithDebInfo | MinSizeRel, default: Debug"
    echo "  arch        x64 | x86 | arm64, default: host architecture"
    echo "  rebuild     Clean the build outputs first, then compile"
    echo "  -t target   Compile only the specified target"
    echo "  -j N        Number of parallel jobs, default: number of CPU cores"
    echo "  -h, --help  Show this help"
    echo
    echo "Examples:"
    echo "  ./projects/make.sh"
    echo "  ./projects/make.sh release"
    echo "  ./projects/make.sh release x86 rebuild"
    echo "  ./projects/make.sh debug -t my_app -j 8"
    echo
}

die() {
    echo "[ERROR] $*" >&2
    exit 1
}

usage_error() {
    echo "[ERROR] $*" >&2
    usage >&2
    exit 1
}

parse_args() {
    while [ $# -gt 0 ]; do
        case "$1" in
            -h|--help)
                usage
                exit 0
                ;;
            debug)          CONFIG="Debug"; shift ;;
            release)        CONFIG="Release"; shift ;;
            relwithdebinfo) CONFIG="RelWithDebInfo"; shift ;;
            minsizerel)     CONFIG="MinSizeRel"; shift ;;
            Debug|Release|RelWithDebInfo|MinSizeRel) shift ;;
            x64|x86|arm64)  ARCH="$1"; shift ;;
            rebuild)        REBUILD=1; shift ;;
            -t)
                [ $# -ge 2 ] || usage_error "Missing value for \"$1\""
                TARGET="$2"
                shift 2
                ;;
            -j)
                [ $# -ge 2 ] || usage_error "Missing value for \"$1\""
                case "$2" in
                    ''|*[!0-9]*|0) usage_error "-j expects a positive integer, got \"$2\"" ;;
                esac
                JOBS="$2"
                shift 2
                ;;
            *)
                echo "[ERROR] Unknown argument: $1" >&2
                usage >&2
                exit 1
                ;;
        esac
    done
    [ -n "$ARCH" ] || ARCH="$(host_arch)"
}

parse_args "$@"

BUILD_DIR="$ROOT/build/$ARCH"

if [ ! -f "$BUILD_DIR/CMakeCache.txt" ]; then
    echo "[INFO] Project is not configured for $ARCH, running cmake.sh first."
    "$SCRIPT_DIR/cmake.sh" "$ARCH" || exit 1
fi

# Build with the same CMake executable that configured the project
CMAKE_EXE="$(sed -n 's/^CMAKE_COMMAND:INTERNAL=//p' "$BUILD_DIR/CMakeCache.txt" | head -n 1)"
if [ -z "$CMAKE_EXE" ]; then
    echo "[ERROR] \"$BUILD_DIR/CMakeCache.txt\" is incomplete or invalid." >&2
    echo "        Run: ./projects/cmake.sh $ARCH clean" >&2
    exit 1
fi
if [ ! -x "$CMAKE_EXE" ]; then
    if command -v cmake >/dev/null 2>&1; then
        CMAKE_EXE="$(command -v cmake)"
    else
        echo "[ERROR] CMake not found: \"$CMAKE_EXE\"" >&2
        echo "        Run: ./projects/cmake.sh $ARCH clean" >&2
        exit 1
    fi
fi

echo "[INFO] Build dir : \"$BUILD_DIR\""
echo "[INFO] Config    : $CONFIG - $ARCH"
echo "[INFO] Jobs      : $JOBS"
echo

BUILD_ARGS=(--build "$BUILD_DIR" --config "$CONFIG" --parallel "$JOBS")
[ -n "$TARGET" ] && BUILD_ARGS+=(--target "$TARGET")
[ "$REBUILD" = "1" ] && BUILD_ARGS+=(--clean-first)

if ! "$CMAKE_EXE" "${BUILD_ARGS[@]}"; then
    echo
    die "Compile failed: $CONFIG - $ARCH"
fi

echo
echo "[INFO] Compile succeeded: $CONFIG - $ARCH"

# ---------- Run tests ----------
SKIP_REASON=""
TESTING="$(sed -n 's/^BUILD_TESTING:[^=]*=//p' "$BUILD_DIR/CMakeCache.txt" | head -n 1)"
case "$TESTING" in
    OFF|FALSE|NO|N|0) SKIP_REASON="BUILD_TESTING is $TESTING" ;;
esac
[ -n "$TARGET" ] && SKIP_REASON="only a single target was built (-t)"
[ "$ARCH" = "arm64" ] && [ "$(host_arch)" != "arm64" ] && SKIP_REASON="arm64 tests cannot run on this machine"
if [ -n "$SKIP_REASON" ]; then
    echo "[INFO] Tests skipped: $SKIP_REASON"
    exit 0
fi

CTEST_EXE="$(sed -n 's/^CMAKE_CTEST_COMMAND:INTERNAL=//p' "$BUILD_DIR/CMakeCache.txt" | head -n 1)"
if [ -z "$CTEST_EXE" ]; then
    echo "[ERROR] CTest not found. Check CMAKE_CTEST_COMMAND in \"$BUILD_DIR/CMakeCache.txt\"" >&2
    exit 1
fi
if [ ! -x "$CTEST_EXE" ]; then
    echo "[ERROR] CTest not found: \"$CTEST_EXE\"" >&2
    echo "        Run: ./projects/cmake.sh $ARCH clean" >&2
    exit 1
fi

echo
echo "[INFO] Running tests: $CONFIG - $ARCH"
TEST_RESULT=0
(cd "$BUILD_DIR" && "$CTEST_EXE" -C "$CONFIG" --verbose --output-on-failure -j "$JOBS") || TEST_RESULT=$?
if [ "$TEST_RESULT" != "0" ]; then
    echo
    die "Tests failed: $CONFIG - $ARCH"
fi

echo
echo "[INFO] Tests passed: $CONFIG - $ARCH"
exit 0

