# Archivos

**Explorador de archivos nativo para KDE Plasma** · C++20 · Qt 6 Widgets · KDE Frameworks 6

Archivos es un gestor de archivos ligero y rápido para Linux/KDE, con interfaz propia dibujada con QPainter (estética plana oscura/clara, translúcida y con blur de KWin), integrado con Solid, KIO y D-Bus como gestor de archivos por defecto de KDE.

![Vista de carpeta con Pineados y previews](docs/capturas/app-carpeta.png)

## Capturas

| | |
|---|---|
| ![Este equipo](docs/capturas/app-este-equipo.png) **Este equipo** — discos, particiones y unidades externas (USB/MTP/Red) | ![Este equipo claro](docs/capturas/app-este-equipo-claro.png) **Estilo claro** — tema “Road” ivory + oro |
| ![Medios virtuales](docs/capturas/app-medios-virtuales.png) **Medios virtuales** — ISOs montadas en solo lectura | ![Papelera](docs/capturas/app-papelera.png) **Papelera** — sistema y volúmenes externos |
| ![Transferencia](docs/capturas/app-transferencia-compacto.png) **Transferencias** — ventana compacta con gráfico, ETA y archivos restantes | ![Eliminación](docs/capturas/app-transferencia-eliminar.png) **Eliminación** — progreso en proceso separado |
| ![Menú contextual](docs/capturas/app-menu-contextual.png) **Menús contextuales** — redondeados, translúcidos y con blur | ![Opciones](docs/capturas/app-opciones.png) **Opciones** — apariencia, opacidad y acento |
| ![Opciones general](docs/capturas/app-opciones-general.png) **Opciones · General** — confirmaciones | ![Opciones vistas](docs/capturas/app-opciones-vistas.png) **Opciones · Vistas** — ocultos, orden, tamaño |
| ![Propiedades](docs/capturas/app-propiedades.png) **Propiedades** — MIME, tamaño, fechas, permisos | ![Renombrado](docs/capturas/app-batch-rename.png) **Renombrado en lote** — patrón y vista previa |
| ![Icono](docs/capturas/app-icono.png) **Ícono de la app** — carpeta naranja propia (`org.rexx.archivos`), instalado en `hicolor` y embebido en la ventana | |

Más capturas en [`docs/capturas/`](docs/capturas/): opciones (General/Vistas), propiedades, renombrado en lote.

## Características

### Navegación y vistas
- **Este equipo** (Solid/UDisks2): discos, particiones, etiquetas, sistemas de archivos, tamaños y chips de montaje (incluye btrfs multi-montaje). Particiones **Sistema** (`/`) y **Boot** etiquetadas y destacadas. Particiones ocultables con persistencia (mostrar ocultas / desocultar / desocultar todas).
- **Unidades externas**: USB reales, **MTP** (Solid `PortableMediaPlayer` → `mtp:/<dispositivo>` vía KIO) y Red, con tarjetas separadas. Auto-refresh por `Solid::DeviceNotifier`, sondeo MTP y al activar la ventana.
- **Auto-montaje** con un clic en particiones desmontadas (`Solid::StorageAccess`, badge “Montando…”, apertura automática al montar). Click derecho → **Agregar auto montaje…** abre un diálogo para editar `/etc/fstab` (UUID o `/dev`, punto de montaje, sistema de archivos, opciones, `dump/pass`, vista previa de la línea, validación y aplicación con `sudo -n`/`pkexec` + backup); si ya existe una entrada la precarga para editarla.
- **Sidebar**: Papelera, **Pineados** (colapsable; anclar carpeta con clic derecho, editar nombre e ícono, reordenar arrastrando, quitar), **Acceso rápido** XDG (colapsable), **Este equipo** con unidades montadas y uso, **Medios virtuales** (ISOs montadas), resumen de capacidad y Opciones.
- **Medios virtuales / ISOs**: doble clic o menú contextual sobre `.iso` → montaje en solo lectura con `fuseiso` (ISO9660/Joliet) o con el servidor FUSE3 propio `archivos-udffuse` para **UDF puro** (ECMA-167: `src/udffuse.cpp`). Desmontar con clic derecho; al cerrar la app se desmonta todo.
- **Grilla de iconos**: multi-selección con click, Ctrl/Shift+click, **marquee con botón izquierdo** desde el fondo y **marquee con botón derecho** (al soltar abre el menú contextual del conjunto); Ctrl+A, Esc, flechas/Home/End/Enter; tamaños chico/mediano/grande; orden por Nombre/Tamaño/Fecha; “carpetas primero”; filtro en vivo; drag & drop; refresco con `KDirWatch`.
- **Recientes** real (KRecentDocument) y **Papelera** unificada.

### Íconos y miniaturas
- **Ícono de la app propio** (`org.rexx.archivos`): SVG `resources/icons/app.svg` + PNG 256/128 instalados en `~/.local/share/icons/hicolor/`, usado tanto en `.desktop` como en la ventana principal y la de transferencias; fallback a `system-file-manager`.
- **Íconos Breeze sólidos** por tipo/MIME (carpetas llenas, PDF, ZIP, ejecutables, etc.), con `IconProvider` (`KF6::IconThemes`) y fallback propio.
- **Miniaturas reales de fotos** (recorte cuadrado, caché por ruta+mtime+tamaño+tamaño/DPR).
- **Carpetas con preview estilo Dolphin** mediante `KIO::PreviewJob` (`directorythumbnail`): fotos, videos y ejecutables en la composición de Dolphin; si KIO no puede generar preview se usa un fallback propio (documentos, subcarpetas).
- **Ejecutables Windows**: ícono real embebido en el PE con `windowsexethumbnail` y, como respaldo (también dentro de ISOs/FUSE), lector PE propio (`src/iconprovider.cpp`).
- **Dispositivos**: pendrive (USB), celular (MTP), RJ45 (Red), DVD (medios virtuales/ISOs).

### Operaciones de archivos
- **Copiar / mover / pegar** con KIO y portapapeles sincronizado con el sistema (`text/uri-list`, GNOME, KDE cut selection).
- **Ventana de transferencias independiente** (`archivos-transfer`, proceso separado, modo compacto): diseño plano acorde al explorador (fondo sólido, hairlines de 1 px, acento azul, sin glass ni gradientes), encabezado con ícono propio, filas `DE`/`A`, sparkline plano de velocidad + barra de progreso, fichas de velocidad/ETA/archivos restantes, archivo actual y botón Cancelar/Cerrar; arrastre por encabezado, minimizar/cerrar. Cerrar Archivos no cancela la transferencia.
- **Eliminación con progreso** (`archivos-transfer --op delete|trash`): borrado permanente o envío a papelera en otro proceso, con conteo de archivos/bytes, restantes, archivo actual, velocidad/ETA y Cancelar; la ventana principal no se congela.
- **Papelera** (`TrashManager`): spec freedesktop para el sistema y por volumen (`.Trash-$uid` / `.Trash/$uid`), Restaurar, Eliminar definitivamente, Vaciar, Sincronizar (detecta huérfanos sin borrarlos). Soporta volúmenes NTFS/fuseblk, FAT/exFAT (permisos sintéticos) y rutas con symlinks (p. ej. `~/Descargas` → otro disco).
- **Menú contextual** propio (`RoundedMenu`): redondeado, translúcido con blur, ítems con acento, separadores; Abrir, Abrir con…, Copiar, Cortar, Pegar, Renombrar / Renombrar en lote, Copiar ubicación, Anclar a Pineados, Montar/Desmontar ISO, Mover a papelera, Eliminar, Propiedades, Crear carpeta, Seleccionar todo, Actualizar.
- **Propiedades** (tipo MIME, ubicación, tamaño de carpetas en worker cancelable, fechas, permisos, dueño/grupo, enlaces) y **renombrado en lote** (`#`/`##`, extensión preservada, previsualización, colisiones, rollback).
- **Atajos**: `Ctrl+C/X/V`, `Supr` (papelera), `Shift+Supr` (permanente), `F2`, `Alt+Return`, `Ctrl+Shift+N`, `F5`, `Ctrl+F`, `Ctrl+H`, `Ctrl+L`, `Alt+←/→/↑`, `Retroceso`, `Ctrl+A`, `Esc`.

### Apariencia y opciones
- Estilos **Claro** (ivory + oro), **Oscuro**, **Translúcido** y **Blur** (por defecto, `KWindowEffects::enableBlurBehind`).
- **Opacidad por estilo** (20–100 %), **color de acento** del sistema KDE o personalizado; confirmaciones de borrado; archivos ocultos; carpetas primero; tamaño de íconos.
- Persistencia de geometría de ventana, secciones del sidebar, orden, pineados y preferencias en `QSettings` (`rexx/archivos`).

### Integración con KDE y XDG
- **Gestor de archivos por defecto**: asociación `inode/directory` → `org.rexx.archivos.desktop`, argumentos `%U`, apertura de rutas, `file://`, `trash:/`, `recentlyused:/` y MTP.
- **D-Bus `org.freedesktop.FileManager1`** (`--daemon`, `src/filemanager1.*`): `ShowFolders`, `ShowItems` (abre la carpeta y selecciona), `ShowItemProperties`, `SortOrderForUrl`; usado por navegadores, portal OpenURI y apps KDE para “Mostrar en carpeta”.
- `.desktop` validado con `desktop-file-validate`, `Icon=org.rexx.archivos`, `InitialPreference=10`, `Categories=Qt;KDE;System;FileTools;FileManager;`, `Keywords`, `StartupWMClass`, `X-KDE-Shortcuts=Meta+E`.
- Auditoría automática de toda la integración en [`tests/kde_default_audit.sh`](tests/kde_default_audit.sh) (57 checks, incluye los 3 íconos instalados).

## Compilación

### Dependencias (Arch Linux)
```bash
sudo pacman -S --needed base-devel cmake ninja pkgconf \
  qt6-base qt6-svg kconfig kcoreaddons solid kio kwindowsystem \
  knotifications kiconthemes breeze-icons kio-extras fuseiso fuse3
```
- `kio-extras` aporta los thumbnailers de Dolphin (`directorythumbnail`, `windowsexethumbnail`, `imagethumbnail`); `ffmpegthumbs` es opcional para previews de video.
- `fuseiso` monta ISO9660/Joliet; `fuse3` es para el helper UDF propio (`archivos-udffuse`).
- Para pruebas D-Bus/escritorio: `glib2` (`gio`), `xdg-utils`, `systemd`.

### Compilar
```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```
Se generan tres ejecutables en `build/`:
- `archivos` — aplicación principal (versión visible con `archivos --version`).
- `archivos-transfer` — ventana/proceso de transferencias y eliminación.
- `archivos-udffuse` — servidor FUSE3 de solo lectura para imágenes UDF.

```bash
./build/archivos
```

### Instalar para el usuario y dejarlo como gestor por defecto de KDE
```bash
scripts/install-user.sh --set-default
```
El script instala (sin tocar `/usr`):
- `~/.local/share/applications/org.rexx.archivos.desktop` (con la ruta real del binario),
- `~/.local/share/dbus-1/services/org.freedesktop.FileManager1.service` → `archivos --daemon`,
- `~/.config/systemd/user/plasma-dolphin.service` (override para que dbus-broker/KDE active Archivos en lugar de Dolphin),
- actualiza bases de datos de escritorio/íconos y `systemctl --user daemon-reload`,
- con `--set-default`, fija `inode/directory=org.rexx.archivos.desktop` en `~/.config/mimeapps.list` mediante `xdg-mime default`.

Para revertir:
```bash
scripts/install-user.sh --uninstall
```
(equivale a `xdg-mime default org.kde.dolphin.desktop inode/directory` y borrar los tres archivos instalados + `systemctl --user daemon-reload`).

## Uso y CLI

```text
archivos [opciones] [ruta|url]...
```

| Opción | Descripción |
|---|---|
| `--theme claro\|oscuro\|translucido\|blur` | Fuerza el estilo visual al iniciar. |
| `--page root\|inicio\|recientes\|papelera\|...` | Página/clave inicial del sidebar. |
| `--select` | Selecciona los archivos/carpetas pasados como argumentos en su carpeta padre. |
| `--daemon` | Servicio D-Bus `org.freedesktop.FileManager1` (sin ventana hasta que se solicite). |
| `--mount-iso <ruta>` | Monta una ISO al iniciar y navega a su contenido (repetible). |
| `--dump-devices` | Imprime discos/particiones/unidades MTP detectadas y sale. |
| `--dump-isos` | Imprime los montajes ISO activos y sale. |
| `--options`, `--options-tab general\|vistas` | Abre el panel de Opciones (pestaña opcional). |
| `--screenshot <png>` | Guarda una captura (útil para pruebas offscreen) y sale. |
| `--help`, `--version` | Ayuda / versión. |

Acepta múltiples rutas o URLs (`file://`, `trash:/`, `recentlyused:/`, `mtp:/...`). Ejemplos:
```bash
./build/archivos ~/Descargas
./build/archivos --select /ruta/a/archivo.txt /ruta/a/otro.txt
./build/archivos "trash:/"
./build/archivos --mount-iso juego.iso
```

## Pruebas
Todas las pruebas son sin ventana (`QT_QPA_PLATFORM=offscreen`); no requieren escritorio visible.

```bash
# Auditoría de integración KDE/Dolphin (57 checks; usa bus D-Bus y config aislados)
tests/kde_default_audit.sh

# Pruebas de integración (requieren compilar los targets de test)
cmake --build build --target medios-virtuales-test iso-manager-test fstab-dialog-test -j
env -u WAYLAND_DISPLAY -u DISPLAY QT_QPA_PLATFORM=offscreen ./build/medios-virtuales-test
env -u WAYLAND_DISPLAY -u DISPLAY QT_QPA_PLATFORM=offscreen ./build/fstab-dialog-test
env -u WAYLAND_DISPLAY -u DISPLAY ./build/iso-manager-test
```
- `medios-virtuales-test`: 57 checks de “Medios virtuales” + sidebar/StorageTree + MainWindow.
- `fstab-dialog-test`: 20 checks del diálogo de auto-montaje (formato, alta, edición, validación; usa `ARCHIVOS_FSTAB` temporal, no toca `/etc/fstab`).
- `iso-manager-test`: 108 checks de `IsoManager` (montaje/desmontaje con `fuseiso`, limpieza de huérfanos, señales, permisos de solo lectura). Los tests generan sus propias imágenes ISO9660 sintéticas (`tests/miniiso.h`), así que no dependen de ISOs ni datos externos; requieren `fuseiso` y `/dev/fuse` disponibles.
- `kde_default_audit.sh`: `.desktop`, MIME por defecto, `xdg-open`, D-Bus `FileManager1`, activación por `.service` de usuario, CLI/URLs y `--select`.

## Estructura del proyecto
```text
CMakeLists.txt              Proyecto y targets: archivos, archivos-transfer, archivos-udffuse, tests
resources/                  Iconos SVG propios, acciones, .qrc, .desktop, servicios D-Bus/systemd
scripts/install-user.sh     Instalación de usuario y configuración como gestor por defecto
src/
  main.cpp                  Arranque, CLI, daemon D-Bus, manejo de URLs
  mainwindow.*              Ventana principal, navegación, operaciones, menús, hooks
  storagetree.*             Vista “Este equipo” (Solid/UDisks2) y Medios virtuales
  sidebar.*                 Sidebar (Papelera, Pineados, Acceso rápido, Este equipo, Medios virtuales)
  dockbar.*                 Dock inferior (navegación, dirección, búsqueda, vista)
  folderview.*              Grilla de iconos, selección, marquee, drag & drop
  iconprovider.*            Iconos Breeze, miniaturas, previews Dolphin/KIO, lector PE
  isomanager.*              Montaje/desmontaje de ISOs (fuseiso + archivos-udffuse)
  udffuse.cpp               Servidor FUSE3 de solo lectura para UDF (ECMA-167)
  mountmanager.*            Auto-montaje Solid
  fstabmountdialog.*        Diálogo de auto-montaje persistente (/etc/fstab)
  transferengine.*          Motor KIO de copia/movimiento y portapapeles
  transfermain.cpp          Ventana compacta archivos-transfer (copiar/mover/eliminar/papelera)
  transfermonitor.*         Monitor overlay histórico (TransferEngine)
  trashmanager.*            Papelera freedesktop (sistema y volúmenes)
  trashview.*               Página Papelera
  contextmenu.*             Menú contextual de archivos
  roundedmenu.*             QMenu redondeado/translúcido con blur
  filemanager1.*            Interfaz D-Bus org.freedesktop.FileManager1
  propertiesdialog.*        Diálogo de propiedades
  batchmanager.* / batchrenamedialog.*  Renombrado en lote
  optionspanel.*            Panel de Opciones
  theme.* / appsettings.*   Paletas, estilos y persistencia
  devices.*                 Detección de discos, particiones, MTP y mountinfo
docs/
  FEATURES.md               Inventario detallado e historial de decisiones
  STACK_VISUAL.md           Análisis estético y de stack
  capturas/                 Capturas de la aplicación
tests/                      Pruebas D-Bus/ISO/Medios virtuales y auditoría KDE
mockup/                     Prototipo visual HTML original
```

## Estado y limitaciones conocidas
- La UI y los flujos principales están verificados con pruebas offscreen y eventos sintéticos; la verificación visual real de blur de KWin, arrastre de ventanas sin marco y diálogos nativos de KIO depende del compositor/escritorio.
- Algunas acciones de la página **Papelera** (“Vaciar papelera”, “Eliminar definitivamente” desde esa vista) todavía se ejecutan en el proceso principal; el borrado/papelera desde la grilla ya usa `archivos-transfer`.
- **Compresión/extracción** de archivos aún no está integrada en la aplicación principal.
- `SortOrderForUrl` devuelve roles `name`/`size`/`modified`; algunos consumidores KDE pueden esperar otros nombres de rol.
- El lector UDF propio cubre UDF 1.02+ típico (un volumen, nombres OSTA); casos raros (VAT, particiones múltiples, UDF 2.60 avanzado) no están soportados.
- La papelera de volúmenes con `.trashinfo` de KIO que contienen `Path` relativo se reporta como aviso al escanear (no se borra ni modifica automáticamente).
- No hay soporte de pestañas ni vista dividida.

## Licencia

MIT © 2026 RexxColder. Ver [`LICENSE`](LICENSE).

## Créditos
- Inspirado visualmente en el fork `rust-explorer` de WinRust y en **Dolphin** de KDE (usado como referencia de comportamiento e integración).
- Usa iconos y recursos de **Breeze / KDE Frameworks 6** instalados en el sistema; los iconos SVG propios de la app están en `resources/icons/`.
- Desarrollado para uso personal; no incluye ni distribuye datos de juegos, ISOs ni archivos del usuario.
