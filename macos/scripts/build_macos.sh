#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
MAC_DIR="$ROOT_DIR/macos"
BUILD_DIR="$MAC_DIR/build"
DIST_DIR="$MAC_DIR/dist"
APP_BUNDLE="$DIST_DIR/Klara.app"
DF_DYLIB="${DF_DYLIB:-}"

echo "=== [1/6] Exporting 5-language i18n from src/i18n.cpp ==="
python3 "$MAC_DIR/scripts/export_i18n.py"

echo "=== [2/6] Building shared C++20 core (klara_core + rnnoise + klara_selftest) ==="
cmake -S "$MAC_DIR" -B "$BUILD_DIR" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=14.2
cmake --build "$BUILD_DIR" -j"$(sysctl -n hw.ncpu)"

echo "=== [3/6] Running offline DSP self-test (klara_selftest) ==="
if [[ -n "$DF_DYLIB" && -f "$DF_DYLIB" ]]; then
  cp "$DF_DYLIB" "$BUILD_DIR/libdeep_filter_ladspa.dylib"
  echo "Bundled DeepFilterNet3 dylib for self-test: $DF_DYLIB"
fi
"$BUILD_DIR/klara_selftest" "$ROOT_DIR/eq_profiles"

echo "=== [4/6] Compiling SwiftUI macOS app (arm64, macOS 14.2+) ==="
rm -rf "$APP_BUNDLE"
mkdir -p \
  "$APP_BUNDLE/Contents/MacOS" \
  "$APP_BUNDLE/Contents/Resources/eq_profiles" \
  "$APP_BUNDLE/Contents/Frameworks"

SWIFT_SOURCES=(
  "$MAC_DIR/app/Sources/KlaraL10n.swift"
  "$MAC_DIR/app/Sources/KlaraAudioEngine.swift"
  "$MAC_DIR/app/Sources/KlaraStore.swift"
  "$MAC_DIR/app/Sources/KlaraViews.swift"
  "$MAC_DIR/app/Sources/KlaraApp.swift"
)

swiftc \
  -swift-version 5 \
  -target arm64-apple-macos14.2 \
  -O \
  -import-objc-header "$MAC_DIR/bridge/klara_core_c.h" \
  "${SWIFT_SOURCES[@]}" \
  -L "$BUILD_DIR" \
  -lklara_core \
  -lrnnoise \
  -lc++ \
  -framework CoreAudio \
  -framework AudioToolbox \
  -framework AVFoundation \
  -framework AppKit \
  -framework SwiftUI \
  -framework UniformTypeIdentifiers \
  -Xlinker -rpath -Xlinker @executable_path/../Frameworks \
  -o "$APP_BUNDLE/Contents/MacOS/Klara"

echo "=== [5/6] Assembling Klara.app bundle & resources ==="
cp "$MAC_DIR/app/Info.plist" "$APP_BUNDLE/Contents/Info.plist"
cp "$ROOT_DIR"/eq_profiles/*.txt "$APP_BUNDLE/Contents/Resources/eq_profiles/"
cp -R "$MAC_DIR"/app/Resources/*.lproj "$APP_BUNDLE/Contents/Resources/"

if [[ -n "$DF_DYLIB" && -f "$DF_DYLIB" ]]; then
  cp "$DF_DYLIB" "$APP_BUNDLE/Contents/Frameworks/libdeep_filter_ladspa.dylib"
  install_name_tool -id @rpath/libdeep_filter_ladspa.dylib "$APP_BUNDLE/Contents/Frameworks/libdeep_filter_ladspa.dylib" || true
fi

# Generate AppIcon.icns from Klara logo
ICONSET_DIR="$BUILD_DIR/AppIcon.iconset"
rm -rf "$ICONSET_DIR"
mkdir -p "$ICONSET_DIR"
BASE_PNG="$BUILD_DIR/klara-icon-1024.png"
if command -v qlmanage >/dev/null 2>&1 && [[ -f "$ROOT_DIR/docs/assets/klara-logo.svg" ]]; then
  qlmanage -t -s 1024 -o "$BUILD_DIR" "$ROOT_DIR/docs/assets/klara-logo.svg" >/dev/null 2>&1 || true
  if [[ -f "$BUILD_DIR/klara-logo.svg.png" ]]; then
    mv "$BUILD_DIR/klara-logo.svg.png" "$BASE_PNG"
  fi
fi
if [[ ! -f "$BASE_PNG" && -f "$ROOT_DIR/docs/assets/klara-logo.png" ]]; then
  sips -z 1024 1024 "$ROOT_DIR/docs/assets/klara-logo.png" --out "$BASE_PNG" >/dev/null
fi
if [[ -f "$BASE_PNG" ]]; then
  for sz in 16 32 128 256 512; do
    sips -z "$sz" "$sz" "$BASE_PNG" --out "$ICONSET_DIR/icon_${sz}x${sz}.png" >/dev/null
    sz2=$((sz * 2))
    sips -z "$sz2" "$sz2" "$BASE_PNG" --out "$ICONSET_DIR/icon_${sz}x${sz}@2x.png" >/dev/null
  done
  iconutil -c icns "$ICONSET_DIR" -o "$APP_BUNDLE/Contents/Resources/AppIcon.icns"
fi

echo "=== [6/6] Ad-hoc codesign, verify & package ZIP ==="
codesign --force --deep --sign - "$APP_BUNDLE"
codesign --verify --deep --strict --verbose=2 "$APP_BUNDLE"

ZIP_PATH="$DIST_DIR/Klara-macOS-arm64.zip"
rm -f "$ZIP_PATH"
ditto -c -k --sequesterRsrc --keepParent "$APP_BUNDLE" "$ZIP_PATH"

echo "=== DONE ==="
ls -lh "$ZIP_PATH"
