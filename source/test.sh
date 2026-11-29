#!/bin/bash
set -euo pipefail
SOURCE_DIR="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR="$(mktemp -d "${TMPDIR:-/tmp}/hwow-tests.XXXXXX")"
trap 'rm -rf "$BUILD_DIR"' EXIT
clang -std=c11 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations \
  -DHW_ENGINE_TEST "$SOURCE_DIR/engine.c" "$SOURCE_DIR/client70938.c" \
  -framework CoreFoundation -o "$BUILD_DIR/engine-tests"
"$BUILD_DIR/engine-tests"
clang -std=c11 -O2 -Wall -Wextra -Werror \
  -DHW70938_TEST "$SOURCE_DIR/client70938.c" -o "$BUILD_DIR/client-tests"
"$BUILD_DIR/client-tests"
python3 "$SOURCE_DIR/../tests/check_catalog.py"
swiftc -swift-version 5 -module-cache-path "$BUILD_DIR/swift-cache" \
  "$SOURCE_DIR/Localization.swift" "$SOURCE_DIR/../tests/LocalizationTests.swift" \
  -o "$BUILD_DIR/localization-tests"
"$BUILD_DIR/localization-tests"

swiftc -swift-version 5 -module-cache-path "$BUILD_DIR/swift-cache" \
  "$SOURCE_DIR/Localization.swift" "$SOURCE_DIR/TeleportCatalog.swift" \
  "$SOURCE_DIR/../tests/TeleportCatalogTests.swift" -o "$BUILD_DIR/catalog-tests"
"$BUILD_DIR/catalog-tests" "$SOURCE_DIR/../resources/TeleportLocations.json"
