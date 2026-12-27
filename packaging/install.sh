#!/usr/bin/env bash
# Instalación desde cero de Archivos (Arch / Debian-Ubuntu / Fedora).
#
# Uso:
#   ./packaging/install.sh [--from-source] [--uninstall]
#
# Si se descarga install.sh suelto del release, baja automáticamente el
# bundle v1.1.0 con el resto de archivos a ~/.cache/archivos/.
#
# Hace:
#   1. Instala las dependencias de compilación y de escritorio del sistema.
#   2. Compila desde el código fuente (o usa el bin/ del bundle en Arch), y
#      copia archivos + archivos-transfer + archivos-udffuse a ~/.local/bin.
#   3. Instala .desktop, servicios D-Bus/systemd, ícono propio y deja Archivos
#      como gestor de archivos por defecto de KDE.
set -euo pipefail

RELEASE_VERSION="1.1.0"
RELEASE_BASE="https://github.com/RexxColder/archivos/releases/download/v${RELEASE_VERSION}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
if [ ! -f "$ROOT/scripts/install-user.sh" ] || [ ! -f "$ROOT/CMakeLists.txt" ]; then
    BUNDLE_DIR="$HOME/.cache/archivos/release-v${RELEASE_VERSION}"
    if [ ! -f "$BUNDLE_DIR/CMakeLists.txt" ]; then
        printf '\n==> Faltan archivos del repo; descargando bundle v%s…\n' "$RELEASE_VERSION"
        mkdir -p "$BUNDLE_DIR"
        URL="${RELEASE_BASE}/archivos-${RELEASE_VERSION}-linux-x86_64.tar.gz"
        if command -v curl >/dev/null 2>&1; then
            curl -fL --max-time 180 "$URL" -o "$BUNDLE_DIR/bundle.tar.gz"
        elif command -v wget >/dev/null 2>&1; then
            wget -q -T 180 -O "$BUNDLE_DIR/bundle.tar.gz" "$URL"
        else
            echo "Se necesita curl o wget para descargar el bundle del release." >&2
            exit 1
        fi
        tar -xzf "$BUNDLE_DIR/bundle.tar.gz" -C "$BUNDLE_DIR"
    fi
    ROOT="$BUNDLE_DIR"
fi
. /etc/os-release
DISTRO_ID="${ID:-}"
DISTRO_LIKE="${ID_LIKE:-}"

FROM_SOURCE=0
UNINSTALL=0
for arg in "$@"; do
    case "$arg" in
        --from-source) FROM_SOURCE=1 ;;
        --uninstall) UNINSTALL=1 ;;
        -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
        *) echo "Opción desconocida: $arg" >&2; exit 2 ;;
    esac
done

say() { printf '\n==> %s\n' "$*"; }
warn() { printf 'AVISO: %s\n' "$*" >&2; }

if [ "$UNINSTALL" = "1" ]; then
    exec bash "$ROOT/scripts/install-user.sh" --uninstall
fi

if command -v sudo >/dev/null 2>&1 && [ "$(id -u)" != "0" ]; then
    SUDO=(sudo)
else
    SUDO=()
fi

say "Detectada distribución: $DISTRO_ID ($DISTRO_LIKE)"
case "$DISTRO_ID" in
    arch|manjaro|endeavouros|cachyos)
        say "Instalando dependencias (Arch)"
        "${SUDO[@]}" pacman -S --needed --noconfirm \
            base-devel cmake ninja pkgconf extra-cmake-modules \
            qt6-base qt6-svg kconfig kcoreaddons solid kio kwindowsystem \
            knotifications kiconthemes breeze-icons kio-extras fuseiso fuse3 \
            xdg-utils glib2
        ;;
    debian|ubuntu|linuxmint|pop|kali|neon)
        say "Instalando dependencias (Debian/Ubuntu)"
        "${SUDO[@]}" apt-get update -qq
        DEBIAN_FRONTEND=noninteractive "${SUDO[@]}" apt-get install -y --no-install-recommends \
            build-essential cmake ninja-build pkg-config extra-cmake-modules \
            qt6-base-dev libqt6svg6-dev \
            libkf6coreaddons-dev libkf6config-dev libkf6solid-dev libkf6kio-dev \
            libkf6windowsystem-dev libkf6notifications-dev libkf6iconthemes-dev \
            fuse3 libfuse3-dev fuseiso breeze-icon-theme xdg-utils \
            desktop-file-utils libglib2.0-bin
        ;;
    fedora|nobara|ultramarine)
        say "Instalando dependencias (Fedora)"
        "${SUDO[@]}" dnf install -y \
            gcc-c++ cmake ninja-build pkgconf-pkg-config extra-cmake-modules \
            qt6-qtbase-devel qt6-qtsvg-devel \
            kf6-kcoreaddons-devel kf6-kconfig-devel kf6-ksolid-devel kf6-kio-devel \
            kf6-kwindowsystem-devel kf6-knotifications-devel kf6-kiconthemes-devel \
            fuse3-devel fuseiso breeze-icon-theme xdg-utils desktop-file-utils
        ;;
    *)
        warn "Distro no reconocida ($DISTRO_ID): instalá manualmente Qt6, KF6, CMake, Ninja, pkgconf y FUSE3."
        ;;
esac

BIN_DIR="$HOME/.local/bin"
mkdir -p "$BIN_DIR"

BUILD_DIR="$ROOT/build"
if [ "$FROM_SOURCE" = "0" ] && [ -x "$ROOT/bin/archivos" ] \
   && ([[ "$DISTRO_ID" == "arch" || "$DISTRO_LIKE" == *arch* ]]); then
    say "Usando binarios precompilados del bundle (Arch)"
    BUILD_DIR="$ROOT/bin"
else
    say "Compilando desde el código fuente"
    cmake -S "$ROOT" -B "$ROOT/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build "$ROOT/build" -j
fi

for exe in archivos archivos-transfer archivos-udffuse; do
    if [ ! -x "$BUILD_DIR/$exe" ]; then
        echo "Falta el ejecutable: $BUILD_DIR/$exe" >&2
        exit 1
    fi
    install -m 0755 "$BUILD_DIR/$exe" "$BIN_DIR/$exe"
done

say "Instalando entrada de menú, ícono y gestor por defecto"
ARCHIVOS_BIN="$BIN_DIR/archivos" bash "$ROOT/scripts/install-user.sh" --set-default

say "Listo. Abrí Archivos desde el menú o ejecutá: $BIN_DIR/archivos"
