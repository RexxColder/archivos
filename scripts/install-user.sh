#!/bin/bash
# Instala Archivos para el usuario actual (sin tocar /usr) y, opcionalmente,
# lo deja como gestor de archivos por defecto de KDE (inode/directory + D-Bus
# org.freedesktop.FileManager1).
#
# Uso: scripts/install-user.sh [--set-default]
#      scripts/install-user.sh --uninstall
#
# Variables: ARCHIVOS_BIN (por defecto <repo>/build/archivos)
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DATA_HOME="${XDG_DATA_HOME:-$HOME/.local/share}"
ICON_ROOT="$DATA_HOME/icons/hicolor"
ICON_SCALABLE="$ICON_ROOT/scalable/apps"
ICON_256="$ICON_ROOT/256x256/apps"
ICON_128="$ICON_ROOT/128x128/apps"
APP_DIR="$DATA_HOME/applications"
DBUS_DIR="$DATA_HOME/dbus-1/services"
UNIT_DIR="$HOME/.config/systemd/user"
if [ -n "${ARCHIVOS_BIN:-}" ]; then
    BIN="$ARCHIVOS_BIN"
elif [ -x "$ROOT/build/archivos" ]; then
    BIN="$ROOT/build/archivos"
elif [ -x "$ROOT/bin/archivos" ]; then
    # Bundle binario del release: los tres ejecutables conviven en bin/.
    BIN="$ROOT/bin/archivos"
else
    BIN="$ROOT/build/archivos"
fi
SET_DEFAULT=0
UNINSTALL=0

for arg in "$@"; do
    case "$arg" in
        --set-default) SET_DEFAULT=1 ;;
        --uninstall) UNINSTALL=1 ;;
        -h|--help)
            sed -n '2,10p' "$0"
            exit 0
            ;;
        *)
            echo "Opción desconocida: $arg" >&2
            exit 2
            ;;
    esac
done

if [ "$UNINSTALL" = "1" ]; then
    rm -f "$APP_DIR/org.rexx.archivos.desktop" \
          "$DBUS_DIR/org.freedesktop.FileManager1.service" \
          "$UNIT_DIR/plasma-dolphin.service" \
          "$ICON_SCALABLE/org.rexx.archivos.svg" \
          "$ICON_256/org.rexx.archivos.png" \
          "$ICON_128/org.rexx.archivos.png"
    if command -v xdg-mime >/dev/null 2>&1; then
        xdg-mime default org.kde.dolphin.desktop inode/directory || true
    fi
    command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$APP_DIR" >/dev/null 2>&1 || true
    command -v kbuildsycoca6 >/dev/null 2>&1 && kbuildsycoca6 --noincremental >/dev/null 2>&1 || true
    command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -f -t "$ICON_ROOT" >/dev/null 2>&1 || true
    command -v systemctl >/dev/null 2>&1 && systemctl --user daemon-reload || true
    echo "Archivos desinstalado del usuario (Dolphin vuelve a ser el gestor por defecto)."
    exit 0
fi

if [ ! -x "$BIN" ]; then
    echo "No se encontró el binario ejecutable: $BIN" >&2
    echo "Compilá primero: cmake -S . -B build -G Ninja && cmake --build build -j" >&2
    exit 1
fi

mkdir -p "$APP_DIR" "$DBUS_DIR" "$UNIT_DIR" "$ICON_SCALABLE" "$ICON_256" "$ICON_128"
if [ -f "$ROOT/resources/icons/app.svg" ]; then
    install -m 0644 "$ROOT/resources/icons/app.svg" "$ICON_SCALABLE/org.rexx.archivos.svg"
fi
if [ -f "$ROOT/resources/icons/app-256.png" ]; then
    install -m 0644 "$ROOT/resources/icons/app-256.png" "$ICON_256/org.rexx.archivos.png"
fi
if [ -f "$ROOT/resources/icons/app-128.png" ]; then
    install -m 0644 "$ROOT/resources/icons/app-128.png" "$ICON_128/org.rexx.archivos.png"
fi

# Las plantillas usan el nombre `archivos`; se reemplaza por la ruta real $BIN.
for pair in \
    "org.rexx.archivos.desktop:$APP_DIR/org.rexx.archivos.desktop" \
    "org.freedesktop.FileManager1.service:$DBUS_DIR/org.freedesktop.FileManager1.service" \
    "plasma-dolphin.service:$UNIT_DIR/plasma-dolphin.service"
do
    src="$ROOT/resources/${pair%%:*}"
    dst="${pair#*:}"
    sed -e "s#^Exec=archivos #Exec=$BIN #" -e "s#^ExecStart=archivos #ExecStart=$BIN #" "$src" > "$dst"
done

chmod 644 "$APP_DIR/org.rexx.archivos.desktop" "$DBUS_DIR/org.freedesktop.FileManager1.service" "$UNIT_DIR/plasma-dolphin.service"
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$APP_DIR" >/dev/null 2>&1 || true
command -v kbuildsycoca6 >/dev/null 2>&1 && kbuildsycoca6 --noincremental >/dev/null 2>&1 || true
command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -f -t "$ICON_ROOT" >/dev/null 2>&1 || true
command -v systemctl >/dev/null 2>&1 && systemctl --user daemon-reload || true

echo "Instalado:"
echo "  $APP_DIR/org.rexx.archivos.desktop"
echo "  $DBUS_DIR/org.freedesktop.FileManager1.service"
echo "  $UNIT_DIR/plasma-dolphin.service"
echo "  $ICON_SCALABLE/org.rexx.archivos.svg (+ PNG 256/128)"

if [ "$SET_DEFAULT" = "1" ]; then
    if command -v xdg-mime >/dev/null 2>&1; then
        xdg-mime default org.rexx.archivos.desktop inode/directory
        echo "Gestor de archivos por defecto: $(xdg-mime query default inode/directory)"
    else
        echo "xdg-mime no está disponible; agregá inode/directory=org.rexx.archivos.desktop en ~/.config/mimeapps.list" >&2
    fi
fi
