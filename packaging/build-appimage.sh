#!/usr/bin/env bash
set -euo pipefail

umask 022

# linuxdeploy must discover the same Qt runtime used by qmake and the plugins.
export QMAKE="${QMAKE:-qmake}"
qt_libs=$("$QMAKE" -query QT_INSTALL_LIBS)
export LD_LIBRARY_PATH="$qt_libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
if [[ $# != 2 ]]; then
    echo "Usage: $0 BUILD_DIRECTORY OUTPUT_DIRECTORY" >&2
    exit 2
fi
build_dir=$(realpath "$1")
mkdir -p "$2"
output_dir=$(realpath "$2")
app_dir=$(mktemp -d)
chmod 755 "$app_dir"
trap 'rm -rf "$app_dir"' EXIT
cmake --install "$build_dir" --prefix "$app_dir/usr"
cp "$app_dir/usr/share/icons/hicolor/256x256/apps/tts-studio.png" "$app_dir/.DirIcon"

export ARCH=x86_64
export APPIMAGE_EXTRACT_AND_RUN=1
export LDAI_OUTPUT="$output_dir/TTS-Studio-x86_64.AppImage"
export EXTRA_QT_MODULES=multimedia
export EXTRA_PLATFORM_PLUGINS="libqoffscreen.so;libqwayland-generic.so"
linuxdeploy-x86_64.AppImage --appdir "$app_dir" --plugin qt --output appimage
chmod +x "$LDAI_OUTPUT"
