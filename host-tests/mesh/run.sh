#!/bin/sh
# Builds and runs the Meshtastic receiver tests. MeshCore is freestanding C++17.
set -e
cd "$(dirname "$0")"
BUILD_DIR="${TMPDIR:-/tmp}/$(basename "${CXX:-c++}")-mesh-tests-$(cd ../.. && pwd | cksum | cut -d" " -f1)"
mkdir -p "$BUILD_DIR"
SRC=../../src/apps_local/mesh
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -O2 -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I$SRC test_mesh.cpp $SRC/MeshCore.cpp -o "$BUILD_DIR/test_mesh"
"$BUILD_DIR/test_mesh"
