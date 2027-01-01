#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."

cmake -S . -B build/mac -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=14.2
cmake --build build/mac --parallel 5
CARGO_NET_GIT_FETCH_WITH_CLI=true CFLAGS="-mmacosx-version-min=14.2" \
    cargo build --release --locked --manifest-path macos/Cargo.toml --target-dir build/cargo -j 5

mkdir -p dist
stage=$(mktemp -d build/package.XXXXXXXX)
trap 'rm -rf "$stage"' EXIT
app="$stage/Klara.app"
resources="$app/Contents/Resources"
mkdir -p "$app/Contents/MacOS" "$resources/licenses"
cp macos/Info.plist "$app/Contents/Info.plist"
mkdir "$resources/eq_profiles"
cp eq_profiles/Klara_{Normal,Normal_Beat,Game_Balanced,Game_Footstep,Game_APEX,Game_Overwatch}.txt "$resources/eq_profiles/"
cp assets/klara_logo.png "$resources/"
cp LICENSE THIRD_PARTY_LICENSES.md "$resources/licenses/"
cp third_party/rnnoise/COPYING "$resources/licenses/RNNoise.txt"
host_triple=$(rustc -vV | sed -n 's/^host: //p')
cargo metadata --filter-platform "$host_triple" --offline --locked --manifest-path macos/Cargo.toml --format-version 1 | python3 -c '
import json, pathlib, shutil, sys
pkg = next(x for x in json.load(sys.stdin)["packages"] if x["name"] == "deep_filter")
root = pathlib.Path(pkg["manifest_path"]).parents[1]
shutil.copyfile(root / "LICENSE-MIT", pathlib.Path(sys.argv[1]) / "DeepFilterNet.txt")
' "$resources/licenses"
icons="$stage/Klara.iconset"
mkdir "$icons"
for size in 16 32 128 256 512; do
    sips -z "$size" "$size" assets/klara_logo.png --out "$icons/icon_${size}x${size}.png" >/dev/null
    sips -z "$((size * 2))" "$((size * 2))" assets/klara_logo.png --out "$icons/icon_${size}x${size}@2x.png" >/dev/null
done
iconutil -c icns "$icons" -o "$resources/Klara.icns"
swiftc -O -parse-as-library -target "$(uname -m)-apple-macosx14.2" \
    -import-objc-header macos/AudioEngine.h macos/Klara.swift macos/Controls.swift \
    macos/Mixer.swift macos/Equalizer.swift \
    build/mac/macos/libklara_audio.a build/mac/librnnoise.a build/cargo/release/libklara_df.a \
    -lc++ -framework AudioToolbox -framework CoreAudio -framework Security \
    -o "$app/Contents/MacOS/Klara"
codesign -s - --force "$app"
codesign --verify --deep --strict "$app"
if [[ -d dist/Klara.app ]]; then mv dist/Klara.app "$stage/previous.app"; fi
mv "$app" dist/Klara.app
