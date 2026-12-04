#!/usr/bin/env bash
# scripts/make_appimage.sh - Build hali as an AppImage
#
# Usage: ./scripts/make_appimage.sh
#
# Requirements:
#   - cmake, g++, pkg-config
#   - libnotcurses-dev, libcurl-dev
#   - appimagetool (https://github.com/AppImage/appimagetool)
#
set -euo pipefail

VERSION=$(grep -oP 'project\(hali VERSION \K[0-9]+\.[0-9]+\.[0-9]+' CMakeLists.txt)
APPNAME="hali"
APPDIR="build/AppDir"
OUTPUT="${APPNAME}-${VERSION}-x86_64.AppImage"

echo "=== Building hali v${VERSION} AppImage ==="

# --- 1. Build ---
mkdir -p build
cd build
cmake .. -DCMAKE_BUILD_TYPE=Release \
         -DCMAKE_INSTALL_PREFIX="${APPDIR}/usr" \
         -DLLAMA_BACKEND=AUTO \
         -DCMAKE_POSITION_INDEPENDENT_CODE=ON
make -j"$(nproc)"
cd ..

# --- 2. Create AppDir structure ---
rm -rf "${APPDIR}"
mkdir -p "${APPDIR}/usr/bin"
mkdir -p "${APPDIR}/usr/share/applications"
mkdir -p "${APPDIR}/usr/share/icons/hicolor/256x256/apps"

# Copy binary
cp build/bin/hali "${APPDIR}/usr/bin/hali"

# Copy desktop entry (AppImageTool looks in AppDir root AND usr/share/applications)
cp share/hali.desktop "${APPDIR}/usr/share/applications/hali.desktop"
cp share/hali.desktop "${APPDIR}/hali.desktop"

# Copy icon (if it exists)
if [ -f share/hali.png ]; then
  cp share/hali.png "${APPDIR}/usr/share/icons/hicolor/256x256/apps/hali.png"
fi

# --- 3. Bundle shared library dependencies ---
echo "Bundling shared libraries..."
LDD_OUTPUT=$(ldd "${APPDIR}/usr/bin/hali" 2>/dev/null || true)
while read -r line; do
  lib_path=$(echo "$line" | grep -oP '\S+ => \K\S+' || true)
  if [ -n "$lib_path" ] && [ -f "$lib_path" ]; then
    # Skip system-critical libs that AppImage runtime provides
    base=$(basename "$lib_path")
    case "$base" in
      ld-linux*|libdl*|libpthread*|librt*|libm*|libc*|libgcc*|libstdc*|libunwind*)
        continue ;;
    esac
    dest_dir="${APPDIR}/usr/lib"
    mkdir -p "$dest_dir"
    cp -n "$lib_path" "$dest_dir/" 2>/dev/null || true
  fi
done <<< "$LDD_OUTPUT"

# --- 4. Create AppRun script ---
cat > "${APPDIR}/AppRun" << 'APPRUN'
#!/bin/sh
export LD_LIBRARY_PATH="$(dirname "$0")/usr/lib:$LD_LIBRARY_PATH"
exec "$(dirname "$0")/usr/bin/hali" "$@"
APPRUN
chmod +x "${APPDIR}/AppRun"

# --- 5. Build AppImage ---
echo "Running AppImageTool..."
# Extract AppImage (avoids FUSE issues on CI)
appimagetool --appimage-extract
./squashfs-root/AppRun "${APPDIR}" "${OUTPUT}"
rm -rf squashfs-root

echo ""
echo "=== Done: ${OUTPUT} ==="
ls -lh "${OUTPUT}"