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
