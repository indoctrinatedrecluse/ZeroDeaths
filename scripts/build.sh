#!/usr/bin/env bash
# Copyright 2026 ZeroDeaths Contributors
# SPDX-License-Identifier: Apache-2.0
#
# Configures, builds, optionally tests, and runs the Zero Deaths C/C++ IDE.
# Compatible with Cygwin, Git Bash / MSYS2, Linux, and macOS.
#
# Examples:
#   ./scripts/build.sh -run
#   ./scripts/build.sh -config release -test -run
#   ./scripts/build.sh -clean -test
#   ./scripts/build.sh --configure-only

set -euo pipefail

# When Cygwin bash is invoked directly without --login (e.g. from PowerShell),
# /usr/bin may not yet be in PATH. Add it carefully at the end so Windows PATH stays intact.
if [[ -d /usr/bin ]]; then
    case ":$PATH:" in
        *:/usr/bin:*) ;;
        *) PATH="$PATH:/usr/bin:/bin" ;;
    esac
    export PATH
fi

CONFIG="debug"
RUN=0
TEST=0
CLEAN=0
CONFIGURE_ONLY=0

usage() {
    cat <<'EOF'
Usage: ./scripts/build.sh [OPTIONS]

Options:
  -config, --config <debug|release>   Build configuration (default: debug)
  -run, --run                         Launch Zero Deaths after building
  -test, --test                       Run CTest suite after building
  -clean, --clean                     Delete build directory before configuring
  -configure-only, --configure-only   Configure only (skip build and tests)
  -h, --help                          Show this help message
EOF
}

to_lower() {
    printf '%s' "${1,,}"
}

while [[ $# -gt 0 ]]; do
    arg_lc="$(to_lower "$1")"
    case "$arg_lc" in
        -config|--config)
            if [[ $# -lt 2 ]]; then
                echo "[build.sh] ERROR: $1 requires 'debug' or 'release'" >&2
                exit 1
            fi
            CONFIG="$(to_lower "$2")"
            shift 2
            ;;
        -run|--run)
            RUN=1
            shift
            ;;
        -test|--test)
            TEST=1
            shift
            ;;
        -clean|--clean)
            CLEAN=1
            shift
            ;;
        -configure-only|--configure-only|-configureonly)
            CONFIGURE_ONLY=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "[build.sh] ERROR: Unknown argument: $1" >&2
            usage >&2
            exit 1
            ;;
    esac
done

if [[ "$CONFIG" != "debug" && "$CONFIG" != "release" ]]; then
    echo "[build.sh] ERROR: Invalid config '$CONFIG' (expected 'debug' or 'release')" >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$REPO_ROOT"

UNAME_S="$(uname -s)"
IS_WIN_BASH=0
IS_CYGWIN=0
case "$UNAME_S" in
    CYGWIN*)
        IS_WIN_BASH=1
        IS_CYGWIN=1
        ;;
    MINGW*|MSYS*)
        IS_WIN_BASH=1
        ;;
esac

to_win_path() {
    if command -v cygpath >/dev/null 2>&1; then
        cygpath -w "$1"
    else
        printf '%s' "$1"
    fi
}

to_unix_path() {
    if command -v cygpath >/dev/null 2>&1; then
        cygpath -u "$1"
    else
        printf '%s' "$1"
    fi
}

if [[ "$IS_WIN_BASH" -eq 1 ]]; then
    PRESET="win-x64-$CONFIG"
    EXE_NAME="ZeroDeaths.exe"
elif [[ "$UNAME_S" == "Darwin" ]]; then
    PRESET="macos-$CONFIG"
    EXE_NAME="ZeroDeaths"
else
    PRESET="linux-$CONFIG"
    EXE_NAME="ZeroDeaths"
fi

BUILD_DIR="$REPO_ROOT/build/$PRESET"

if [[ "$CLEAN" -eq 1 && -d "$BUILD_DIR" ]]; then
    echo "[build.sh] Cleaning $BUILD_DIR ..."
    rm -rf "$BUILD_DIR"
fi

if [[ "$IS_WIN_BASH" -eq 1 ]]; then
    # Locate vswhere.exe cleanly on Cygwin / MSYS2 / Git Bash
    VSWHERE_WIN='C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
    if [[ -n "${PROGRAMFILES_X86:-}" ]]; then
        VSWHERE_WIN="${PROGRAMFILES_X86}\\Microsoft Visual Studio\\Installer\\vswhere.exe"
    elif [[ -n "${ProgramFiles:-}" && -e "$(to_unix_path "${ProgramFiles} (x86)\\Microsoft Visual Studio\\Installer\\vswhere.exe")" ]]; then
        VSWHERE_WIN="${ProgramFiles} (x86)\\Microsoft Visual Studio\\Installer\\vswhere.exe"
    fi
    VSWHERE_UNIX="$(to_unix_path "$VSWHERE_WIN")"
    if [[ ! -f "$VSWHERE_UNIX" ]]; then
        echo "[build.sh] ERROR: vswhere.exe not found at $VSWHERE_WIN" >&2
        echo "  Please install Visual Studio with the 'Desktop development with C++' workload." >&2
        exit 1
    fi

    VS_PATH_WIN="$("$VSWHERE_UNIX" -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | tr -d '\r')"
    if [[ -z "$VS_PATH_WIN" ]]; then
        echo "[build.sh] ERROR: Visual Studio with MSVC x64 tools not found." >&2
        exit 1
    fi
    VS_PATH_UNIX="$(to_unix_path "$VS_PATH_WIN")"
    VCVARS_WIN="${VS_PATH_WIN}\\VC\\Auxiliary\\Build\\vcvars64.bat"

    if [[ -z "${VCPKG_ROOT:-}" ]]; then
        BUNDLED_VCPKG_WIN="${VS_PATH_WIN}\\VC\\vcpkg"
        BUNDLED_VCPKG_UNIX="$(to_unix_path "$BUNDLED_VCPKG_WIN")"
        if [[ -f "$BUNDLED_VCPKG_UNIX/scripts/buildsystems/vcpkg.cmake" ]]; then
            export VCPKG_ROOT="$BUNDLED_VCPKG_WIN"
        else
            echo "[build.sh] ERROR: VCPKG_ROOT is not set and bundled vcpkg was not found at $BUNDLED_VCPKG_WIN" >&2
            exit 1
        fi
    else
        # Ensure VCPKG_ROOT is passed to cmd.exe/CMake in Windows path form
        export VCPKG_ROOT="$(to_win_path "$VCPKG_ROOT")"
    fi

    # Prepend LLVM, ~/.local/bin, and Python (for lldb-dap python3.dll) when present
    EXTRA_WIN_PATH=""
    if [[ -n "${LOCALAPPDATA:-}" ]]; then
        PY_ROOT_UNIX="$(to_unix_path "${LOCALAPPDATA}\\Python")"
        if [[ -d "$PY_ROOT_UNIX" ]]; then
            for d in $(ls -1dr "$PY_ROOT_UNIX"/pythoncore-* 2>/dev/null || true); do
                if [[ -f "$d/python3.dll" ]]; then
                    EXTRA_WIN_PATH="$(to_win_path "$d");$EXTRA_WIN_PATH"
                    break
                fi
            done
        fi
    fi
    if [[ -d "$(to_unix_path 'C:\Program Files\LLVM\bin')" ]]; then
        EXTRA_WIN_PATH="C:\\Program Files\\LLVM\\bin;${EXTRA_WIN_PATH}"
    fi
    if [[ -n "${USERPROFILE:-}" && -d "$(to_unix_path "${USERPROFILE}\\.local\\bin")" ]]; then
        EXTRA_WIN_PATH="$(to_win_path "${USERPROFILE}\\.local\\bin");${EXTRA_WIN_PATH}"
    fi

    CONFIGURE_ARGS="cmake --preset $PRESET -DZD_ENABLE_TERMINAL=OFF -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON -DCMAKE_DISABLE_FIND_PACKAGE_OpenSSL=ON -DCMAKE_DISABLE_FIND_PACKAGE_PCRE=ON -DCMAKE_DISABLE_FIND_PACKAGE_GSSAPI=ON"
    if [[ -d "$BUILD_DIR/vcpkg_installed" ]]; then
        CONFIGURE_ARGS="$CONFIGURE_ARGS -DVCPKG_MANIFEST_INSTALL=OFF"
    fi

    BUILD_DIR_WIN="$(to_win_path "$BUILD_DIR")"
    TMP_BAT="$(mktemp "${TMPDIR:-/tmp}/zd_build_XXXXXX.cmd")"
    trap 'rm -f "$TMP_BAT"' EXIT
    {
        printf '@echo off\r\n'
        printf 'call "%s" || exit /b %%ERRORLEVEL%%\r\n' "$VCVARS_WIN"
        if [[ -n "$EXTRA_WIN_PATH" ]]; then
            printf 'set "PATH=%s%%PATH%%"\r\n' "$EXTRA_WIN_PATH"
        fi
        printf '%s || exit /b %%ERRORLEVEL%%\r\n' "$CONFIGURE_ARGS"
        if [[ "$CONFIGURE_ONLY" -eq 0 ]]; then
            printf 'cmake --build --preset %s || exit /b %%ERRORLEVEL%%\r\n' "$PRESET"
        fi
        if [[ "$TEST" -eq 1 && "$CONFIGURE_ONLY" -eq 0 ]]; then
            printf 'ctest --test-dir "%s" --output-on-failure || exit /b %%ERRORLEVEL%%\r\n' "$BUILD_DIR_WIN"
        fi
    } > "$TMP_BAT"
    TMP_BAT_WIN="$(to_win_path "$TMP_BAT")"

    echo "[build.sh] Env: $UNAME_S"
    echo "[build.sh] VS: $VS_PATH_WIN"
    echo "[build.sh] VCPKG_ROOT: $VCPKG_ROOT"
    echo "[build.sh] Preset: $PRESET"

    # Execute the generated .cmd file cleanly (avoids Cygwin/MSYS nested quote escaping bugs)
    if [[ "$IS_CYGWIN" -eq 1 ]]; then
        cmd.exe /c "$TMP_BAT_WIN"
    else
        MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*' cmd.exe /c "$TMP_BAT_WIN"
    fi
else
    # Linux / macOS native Ninja preset
    CONFIGURE_ARGS=(cmake --preset "$PRESET" -DZD_ENABLE_TERMINAL=OFF)
    if [[ "$CONFIG" == "release" ]]; then
        CONFIGURE_ARGS+=(-DCMAKE_BUILD_TYPE=Release)
    fi
    echo "[build.sh] Env: $UNAME_S"
    echo "[build.sh] Preset: $PRESET"
    "${CONFIGURE_ARGS[@]}"
    if [[ "$CONFIGURE_ONLY" -eq 0 ]]; then
        cmake --build "$BUILD_DIR"
    fi
    if [[ "$TEST" -eq 1 && "$CONFIGURE_ONLY" -eq 0 ]]; then
        ctest --test-dir "$BUILD_DIR" --output-on-failure
    fi
fi

if [[ "$CONFIGURE_ONLY" -eq 1 ]]; then
    echo "[build.sh] Configure complete."
    exit 0
fi

EXE="$BUILD_DIR/$EXE_NAME"
if [[ ! -f "$EXE" ]]; then
    echo "[build.sh] ERROR: Expected executable not found at $EXE" >&2
    exit 1
fi

# Verify skull icon assets are staged alongside the executable
ICONS_DIR="$BUILD_DIR/resources/icons"
for icon in zerodeaths.ico zerodeaths.png zerodeaths-32.png zerodeaths-16.png; do
    if [[ ! -f "$ICONS_DIR/$icon" ]]; then
        echo "[build.sh] WARNING: Missing staged icon asset: $ICONS_DIR/$icon" >&2
    fi
done

echo "[build.sh] Built: $EXE"

if [[ "$RUN" -eq 1 ]]; then
    echo "[build.sh] Launching Zero Deaths ..."
    if [[ "$IS_CYGWIN" -eq 1 ]] && command -v cygstart >/dev/null 2>&1; then
        cygstart -d "$BUILD_DIR" "$EXE"
    elif [[ "$IS_WIN_BASH" -eq 1 ]]; then
        (cd "$BUILD_DIR" && nohup "./$EXE_NAME" >/dev/null 2>&1 &)
    else
        (cd "$BUILD_DIR" && nohup "./$EXE_NAME" >/dev/null 2>&1 &)
    fi
fi
