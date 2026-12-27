# Archivos v1.1.0 — icono propio, ventana de transferencias rediseñada y auto-montaje en fstab

## Novedades

- **Ícono propio (`org.rexx.archivos`)**: se dejó de usar el ícono de Dolphin del tema (`org.kde.dolphin`). El SVG de la carpeta naranja + PNG 256/128 se instalan en `~/.local/share/icons/hicolor/` y se muestran en el menú, en la ventana principal y en la de transferencias.
- **Ventana de copia/movimiento/eliminación rediseñada**: interfaz plana coherente con el explorador (fondo sólido, hairlines de 1 px, acento azul, sin glass ni gradientes), con filas `DE`/`A`, sparkline plano + barra de progreso, fichas de velocidad/ETA/archivos restantes y botón Cancelar/Cerrar. Sigue corriendo en proceso aparte y permite cancelar sin congelar la app.
- **Auto-montaje persistente desde el menú contextual**: click derecho sobre una unidad sin montar → **Agregar auto montaje…** abre un diálogo para editar `/etc/fstab` (UUID o `/dev/`, punto de montaje con selector de carpeta, FS, opciones, dump/pass, vista previa y validación). Detecta con `lsblk`/`blkid`, precarga entradas existentes, aplica con `sudo -n`/`pkexec` con backup de `/etc/fstab` y opción de montar en el acto.
- **Instalador fresco `packaging/install.sh`** (Arch / Debian-Ubuntu / Fedora): instala dependencias (Qt6, KF6, FUSE3), compila o usa el `bin/` del bundle, instala los tres ejecutables en `~/.local/bin`, el ícono, el `.desktop` y configura Archivos como gestor por defecto de KDE.

## Descargar e instalar

```bash
# Recomendado: bundle con fuentes + binarios precompilados (Arch)
tar -xzf archivos-1.1.0-linux-x86_64.tar.gz
cd archivos-1.1.0-linux-x86_64  # o la carpeta extraída
./packaging/install.sh

# En Debian/Ubuntu/Fedora compila desde las fuentes del bundle:
./packaging/install.sh --from-source
```

Si ya tenés el repo clonado: `cmake -S . -B build -G Ninja && cmake --build build -j && ./scripts/install-user.sh --set-default`.

## Verificado

- `tests/kde_default_audit.sh`: **57/57** (incluye `Icon=org.rexx.archivos` y los 3 íconos instalados).
- `medios-virtuales-test`: **57/57**; `iso-manager-test`: **108/108**; `fstab-dialog-test`: **20/20** (usa `ARCHIVOS_FSTAB` temporal, no modifica `/etc/fstab`).
- `archivos-transfer --op copy/move/delete/trash` con `--screenshot`; compilación limpia con CMake/Ninja.

## Requisitos

Linux x86-64, KDE Plasma / Qt 6 + KDE Frameworks 6, PipeWire no requerido. Para ISOs: `fuseiso` (ISO9660) y `fuse3` (UDF propio). Para escribir `/etc/fstab`: `sudo` sin password o `pkexec`/polkit.
