#!/bin/bash
set -euo pipefail
SOURCE_DIR="$(cd "$(dirname "$0")" && pwd)"
PACKAGE_DIR="$(cd "$SOURCE_DIR/.." && pwd)"
OUTPUT_APP="${HWOW_OUTPUT_APP:-$PACKAGE_DIR/H-WoW Local.app}"
BUILD_DIR="$(mktemp -d "${TMPDIR:-/tmp}/hwow-local-build.XXXXXX")"
trap 'rm -rf "$BUILD_DIR"' EXIT
SDK_PATH="$(xcrun --show-sdk-path)"
ARCH_NAME="$(uname -m)"
if [[ "$ARCH_NAME" != "arm64" ]]; then
  printf '%s\n' 'H-WoW currently supports Apple Silicon and ARM64 game clients only.' >&2
  exit 1
fi
export CLANG_MODULE_CACHE_PATH="$BUILD_DIR/module-cache"
export SWIFTPM_MODULECACHE_OVERRIDE="$BUILD_DIR/swift-cache"
STAGED_APP="$BUILD_DIR/H-WoW Local.app"
mkdir -p "$STAGED_APP/Contents/MacOS" "$STAGED_APP/Contents/Resources"
clang -std=c11 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations \
  -isysroot "$SDK_PATH" -mmacosx-version-min=14.0 \
  -c "$SOURCE_DIR/engine.c" -o "$BUILD_DIR/engine.o"
clang -std=c11 -O2 -Wall -Wextra -Werror \
  -isysroot "$SDK_PATH" -mmacosx-version-min=14.0 \
  -c "$SOURCE_DIR/client70938.c" -o "$BUILD_DIR/client70938.o"
swiftc -O -swift-version 5 -target "$ARCH_NAME-apple-macosx14.0" \
  -sdk "$SDK_PATH" -module-cache-path "$BUILD_DIR/swift-cache" \
  -import-objc-header "$SOURCE_DIR/engine.h" \
  "$SOURCE_DIR/Localization.swift" "$SOURCE_DIR/TeleportCatalog.swift" "$SOURCE_DIR/App.swift" "$BUILD_DIR/engine.o" "$BUILD_DIR/client70938.o" -framework AppKit -framework CoreFoundation \
  -o "$STAGED_APP/Contents/MacOS/HWoWLocal"
cp "$SOURCE_DIR/Info.plist" "$STAGED_APP/Contents/Info.plist"
if [[ -f "$PACKAGE_DIR/resources/AppIcon.icns" ]]; then
  cp "$PACKAGE_DIR/resources/AppIcon.icns" "$STAGED_APP/Contents/Resources/AppIcon.icns"
fi
if [[ -f "$PACKAGE_DIR/resources/TeleportLocations.json" ]]; then
  cp "$PACKAGE_DIR/resources/TeleportLocations.json" "$STAGED_APP/Contents/Resources/TeleportLocations.json"
fi
codesign --force --sign - --options runtime \
  --entitlements "$SOURCE_DIR/debugger.entitlements" "$STAGED_APP"
codesign --verify --strict "$STAGED_APP"
ditto "$STAGED_APP" "$OUTPUT_APP"
codesign --verify --strict "$OUTPUT_APP"
printf 'Built: %s\n' "$OUTPUT_APP"
