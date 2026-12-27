#!/usr/bin/env bash
# Genera el bundle binario de un release en dist/ a partir del código actual.
#   ./packaging/build-release.sh
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
VERSION="$(sed -n 's/^project(archivos VERSION \([^ ]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
[ -n "$VERSION" ] || { echo "No se pudo leer la versión de CMakeLists.txt" >&2; exit 1; }

STAGE="$ROOT/dist/stage"
DIST="$ROOT/dist"
mkdir -p "$DIST"

say() { printf '\n==> %s\n' "$*"; }

say "Compilando v$VERSION"
cmake -S "$ROOT" -B "$ROOT/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$ROOT/build" -j

say "Armando bundle"
rm -rf "$STAGE"
mkdir -p "$STAGE/bin"
for exe in archivos archivos-transfer archivos-udffuse; do
    install -m 0755 "$ROOT/build/$exe" "$STAGE/bin/$exe"
done
cp -a "$ROOT/resources" "$STAGE/resources"
cp -a "$ROOT/scripts" "$STAGE/scripts"
mkdir -p "$STAGE/packaging"
cp -a "$ROOT/packaging/install.sh" "$STAGE/packaging/install.sh"
cp -a "$ROOT/docs" "$STAGE/docs"
cp -a "$ROOT/src" "$STAGE/src"
cp -a "$ROOT/tests" "$STAGE/tests"
cp -a "$ROOT/CMakeLists.txt" "$ROOT/README.md" "$ROOT/LICENSE" "$STAGE/"

ARCHIVE="$DIST/archivos-${VERSION}-linux-x86_64.tar.gz"
tar -czf "$ARCHIVE" -C "$STAGE" .
(cd "$DIST" && sha256sum "$(basename "$ARCHIVE")" > "SHA256SUMS")
say "Generado: $ARCHIVE"
cat "$DIST/SHA256SUMS"
