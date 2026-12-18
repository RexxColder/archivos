# Stack y visual — referencia del fork de WinRust (rust-explorer)

Fecha: 18/12/2026 · Estado: **visual decidido y aplicado**; **stack decidido: Opción A — Qt6 Widgets + KF6 (C++) con chrome pintado con QPainter**. Esqueleto compilando en `src/` (ver sección 6).

Fuente inspeccionada: `RexxColder/WinRust`, rama **`fork`** (commit `ca8c0a9`, "release: v0.5.16", 26/11/2026). La rama `main` del fork quedó atrás (v0.5.8); los cambios propios están en `fork`. Lo que nos importa es `plugins/rust-explorer/`.

---

## 1. Qué es el file explorer del fork

Gestor de archivos + shell replacement para Windows, escrito en **Rust puro** (~12.100 líneas en `plugins/rust-explorer/src/`), sin framework de UI. Licencia MIT/Apache-2.0 (compatible con reutilizar ideas/código).

| Módulo | Qué hace |
|---|---|
| `main.rs` (3.484 líneas) | ventana, mensajes Win32, listado (`std::fs`), tabs, historial, operaciones, atajos, vista "Este equipo", papelera, escritorio (`--desktop`) |
| `ui.rs` (1.727) | chrome pintado a mano (tabs en la barra de título, toolbar, pill de dirección, barra de estado), lista nativa tematizada y custom draw (filas, grilla de 48 px, celdas de discos), panel de navegación (Acceso rápido / Este equipo / extraíbles / red / papelera), frost/blur real |
| `jobs.rs` (812) | copiador propio multihilo (1 MB chunks, 3–4 archivos en paralelo en SSD, sin buffer para >256 MB), pack ZIP y extracción ZIP/7z, progreso y cancelación |
| `drives.rs` (166) | discos leídos en workers con deadline de 3 s y caché (un USB muerto no congela la ventana) vía `GetDriveTypeW`, `GetVolumeInformationW`, `GetDiskFreeSpaceExW`, `SHGetFileInfoW` |
| `menu.rs` (855) | menú contextual propio estilo Win11: redondeado, blur, íconos, atajos, submenús (reemplaza `TrackPopupMenu`) |
| `props.rs` (823) | hoja de propiedades propia (tipo, ubicación, tamaño de carpeta en worker, fechas, atributos, discos con barra usado/libre, ítems de papelera) |
| `openwith.rs` (1.502) | selector "Abrir con" propio, persistencia, lanzar handler directo |
| `marquee.rs` (335) | selección por lazo (escritorio y lista) |
| `zipx.rs` (1.573) | motor ZIP propio (deflate/inflate/contenedor), abrir `.zip` como carpeta |
| `shellwin.rs` (228) | registrarse como shell window para "Mostrar en carpeta" desde otras apps (`IFileOperation`/shell) |
| `we.rs` (605) | integración Wallpaper Engine para el escritorio |

### Stack concreto

- **Lenguaje:** Rust 2024, workspace Cargo, release con `opt-level = "s"`, LTO, `panic = "abort"`, strip.
- **Sistema:** crates `windows` 0.62 y `windows-sys` 0.61 (Win32 directo); `sevenz-rust2` para 7z. Sin egui/Qt/GTK/Electron/.NET.
- **UI:** GDI con doble buffer + **GDI+** solo para formas redondeadas antialiaseadas; controles nativos (SysListView32 en modo virtual/owner-data, themed dark con `SetWindowTheme("DarkMode_Explorer")`); DWM para título oscuro/esquinas redondeadas; `uxtheme` export 135/136 para menús oscuros.
- **Look & feel:** paleta compartida en `common/src/style.rs` (8 estilos: Normal, Terminal, Floating dock, Tiling, White road, Ruby, Win98, Win7; el screenshot es **Normal**), leída por todos los programas; tipografía Segoe UI escalada por DPI; hover/click con easing por temporizador (120 ms in / 200 ms out); **frost real** opcional capturando la pantalla detrás y aplicando 3 pasadas de blur (no translucidez).
- **Arquitectura:** hilos worker (drives, thumbnails, jobs, red, búsqueda, papelera) que devuelven resultados por `PostMessage`; nada bloqueante en el hilo de UI; cachés (drives, red, iconos).
- **Tamaño/rendimiento:** binario ~1,38 MB, arranque ~60 ms, ~21,5 MB de RAM en escritorio; copia de 5.000 archivos 7× más rápida que `IFileOperation`; ZIP 64× más rápido que `Compress-Archive` (medidos en `docs/PERFORMANCE.md`).

**Conclusión de stack:** es un explorer *nativo de plataforma*, no portable tal cual: Win32 es el corazón (lista virtual, iconos shell, IFileOperation, OLE drag & drop, menús, Voleo). Para Linux hay que rehacer la capa de plataforma; lo que sí se reutiliza es el enfoque (Rust si se elige Rust, chrome pintado a mano, poco peso, workers, paleta única, flat dark).

---

## 2. Lenguaje visual del fork (lo que adoptamos)

### Paleta (estilo Normal, oscuro)

| Token | Valor | Uso |
|---|---|---|
| `bg` | `#161618` `rgb(22,22,24)` | fondo general, sidebar, chrome |
| `list` | `#111113` (bg + 22% negro) | superficie hundida de listas / cards |
| `pill` | `#0e0e10` (bg + 35% negro) | pill de dirección, campos, contenedores |
| `line` | `#2e2e32` | hairlines, bordes de 1 px |
| `hover` | `#242428` | hover de filas/botones |
| `active` | `#2c2c31` | fila activa / seleccionada |
| `accent` | `#0a84ff` | único azul: barra activa, foco, progreso, tag de unidad |
| `accent-bg` | `#123a63` (bg + 30% accent) | tags con texto blanco (unidad, punto de montaje) |
| `text` | `#f5f5f7` | texto principal |
| `dim` | `#8e8e93` | texto secundario, metadatos, labels de sección |
| selección | `text` al 14 % (hover 20 %) | "wash" blanquecino; el azul queda reservado para acciones |
| peligro | `#ff453a` | disco > 90 % lleno / cerrar |

Estilo claro disponible: **Road** (ivory `#f7f5f0`, línea `#e2dccf`, hover `#eee9de`, acento oro `#b08634`, texto `#1c1a16`) — también aplicado en el mockup.

### Reglas de forma y composición

- **Plano de verdad:** sin gradientes, sin glow, sin sombras grandes, sin glass; solo hairlines de 1 px, fondos sólidos y transiciones cortas de color (~120 ms).
- Radios: 8–10 px en filas/cards/botones, 18 px en pills (dirección, búsqueda, toggle de vista), 3 px en tags.
- Tipografía: sans (Segoe UI; en Linux Noto Sans), 13 px UI, 11–12 px secundario, títulos de sección en 11 px semibold uppercase con **hairline debajo**; íconos de 16 px; grilla de iconos de **48 px** con etiquetas de 11–12 px.
- **Sidebar de 232 px:** `ACCESO RÁPIDO` (Inicio, Escritorio, Descargas, Documentos, Proyectos, Herramientas, Imágenes, Música, Videos) y `ESTE EQUIPO` (Este equipo, discos con barra de uso azul y "X GB libres de Y GB", extraíbles, red, papelera). Fila activa: fondo `active`, barra vertical azul de 3 px a la izquierda, ícono azul. Quick access se puede pin/unpin y reordenar por drag & drop.
- **Chrome (arriba en el fork):** tabs en la barra de título con subrayado azul de 2 px, botones de ventana a la derecha; fila de toolbar con atrás/adelante/subir/recargar + acciones (cortar, copiar, pegar, renombrar, eliminar, ojo de ocultos) + pill de dirección con migas + lupa + toggle de vista. (En nuestro template la navegación vive en un **dock inferior**, mismo lenguaje).
- **Vista "Este equipo":** grilla de unidades; cada celda = icono de disco, nombre de volumen, tag azul con letra de unidad y línea `X GB libres de Y GB`.
- **Lista de detalles:** filas de 36 px; selección con wash blanquecino + marcador blanco de 3 px a la izquierda; hover apenas más claro; cabecera con columna activa en semibold y flecha.
- **Barra de estado:** 26 px, izquierda "N elementos · N seleccionados · tamaño" (o progreso de copia), derecha orden (`Nombre ↑`).
- **Menú contextual propio:** oscuro, redondeado, blur, íconos + atajos + submenús; toasts de copia con barra, velocidad, ETA y sparkline de lectura/escritura.

### Features extra del fork (respecto de upstream v0.5.8)

- "Este equipo" como vista por defecto (todas las unidades), tabs movidos a la barra de título, papelera/red/extraíbles en el panel de navegación, quick access con pin/unpin/reordenar.
- Vista de Papelera con Restaurar / Vaciar / eliminar permanente si la papelera falla, con iconos reales del payload.
- Hoja de propiedades propia (incluye discos con barra total/libre/usado y papelera).
- Copias con notificación a la barra de tareas: progreso, velocidad, ETA, gráfico de 30 s, pin para mantener el toast.
- Menú contextual propio y selector "Abrir con" propio; ojo de archivos ocultos en la toolbar; agrupación por fecha; grid de 48 px; miniaturas.
- Búsqueda vía servicio `rs` (Alt+Espacio / `? términos` en la barra), copiar/pegar, ZIP/7z, atajos, botones laterales del mouse atrás/adelante, "Mostrar en carpeta" desde otras apps, escritorio con iconos propios.

---

## 3. Cómo se traduce a nuestro explorador Linux/KDE

**Layout:** se mantiene el template aprobado (árbol "Este Equipo" como panel principal, quick access a la izquierda, dock inferior, externos USB/MTP/Red abajo). **Piel:** toda la del fork (flat dark, azul único, hairlines, tipografía compacta, tags azules, sin glow/gradientes). Aplicado ya en `mockup/index.html`:

- Sidebar 232 px con secciones `ACCESO RÁPIDO` y `ESTE EQUIPO` (label uppercase + hairline), fila activa con barra azul de 3 px, resumen de almacenamiento con barra azul y tema claro/oscuro.
- Árbol con líneas de 1 px, nodo "Este equipo" y chip azul; discos con barra segmentada azul; particiones en cards planas con tags azules de montaje (sin punto ni glow) y "Sin montar" en borde punteado.
- Externos: cards planas con hairline de sección, íconos monocromos, estados vacíos simples.
- Grilla de iconos: tiles sin fondo de gradiente; íconos de línea planos coloreados por tipo (carpeta azul como Breeze); hover wash; selección wash blanquecino; sin bordes ni glow.
- Dock inferior: chrome plano tipo fork — botones 34 px, pill de dirección de 18 px de radio, búsqueda en pill, toggle de vista en pill; barra de estado no (el dock ya cumple).
- Tema claro = estilo **Road** del fork (ivory + oro).

**Equivalencias Win32 → Linux/KDE** (si vamos por Qt/KF6):

| Fork WinRust (Windows) | Nuestro explorer (Linux/KDE) |
|---|---|
| `std::fs` + ListView virtual | `KDirLister` / `KFileItem` / `KIO` (o `std::fs` si se va por Rust puro) |
| `IFileOperation` / shell copy / recycle | `KIO::CopyJob`, `KIO::DeleteOrTrashJob`, `KIO::FileUndoManager`, worker trash |
| Shell context menu + `ShellExecuteEx` | `KFileItemActions` + service menus `.desktop` + menú oscuro propio |
| `SHGetFileInfo` / shell icons | `KIconThemes` / tema de iconos freedesktop |
| `drives.rs` (`GetDriveTypeW`, `GetDiskFreeSpaceExW`) | Solid (`Block`, `StorageDrive`, `StorageVolume`, `StorageAccess`) / UDisks2 (D-Bus) |
| `WNetEnumResource` (red) | workers KIO (smb/sftp/nfs/ftp/remote:/) o GVfs |
| `rs-search` (MFT) | Baloo / búsqueda simple KIO o walk propio |
| `props.rs` | `KPropertiesDialog` o hoja propia con `KFileMetaData` |
| GDI + GDI+ doble buffer | `QPainter` sobre `QWidget` custom (o `egui` si Rust) |
| DWM dark title / uxtheme | KWindowSystem / KColorScheme + chrome propio |
| `IClipboard`/OLE DnD | `QMimeData`/`QDrag` (o X11/Wayland DnD en Rust) |
| Notificaciones a la barra | `KNotification` / toast propio |

---

## 4. Stack: opciones y recomendación

El fork no se puede compilar en Linux (Win32 puro). Lo que hay que decidir es con qué se hace la capa Linux:

### Opción A — Qt6 Widgets + KF6 (C++), chrome pintado a mano  ★ recomendada si cuentan las features KDE

- **A favor:** todas las integraciones de `docs/FEATURES.md` Fase 4 salen directo con KF6 (KIO + workers sftp/smb/nfs/ftp/mtp/archive/trash, `KDirLister`, jobs con diálogos de conflicto, Solid/UDisks2, Baloo, service menus, KCMs, KNotification, KDBusService/`FileManager1`, KParts/Konsole). Drag & drop, portapapeles de archivos y accesibilidad nativos. La estética del fork se replica fácil con `QPainter` (rounded rects antialias, hairlines, pills) y un `QWidget` custom para el árbol y la grilla. Es el equivalente exacto de "shell API + GDI" en Linux ("KF6 + QPainter"). Qt 6.12 y KF6 6.33 ya están instalados (falta `extra-cmake-modules` para compilar). Dolphin clonado como referencia.
- **En contra:** C++20 (no Rust); binario más grande que 1,4 MB; no es "un solo archivo" como el fork.

### Opción B — Rust + egui/eframe (mismo lenguaje que el fork y que `tiny-torrent`)

- **A favor:** Rust, un binario chico, UI custom fácil de dibujar igual que el fork; `zbus` para UDisks2 (discos, montar/desmontar, hotplug) y `D-Bus` para `FileManager1`; XDG trash; service menus `.desktop`; `notify`/inotify; `rfd` para diálogos; archivos ZIP/7z; búsqueda propia; `eframe` ya conocido.
- **En contra:** sin KIO/KF6 directo: MTP/red requieren GVfs (hoy no está instalado; se puede instalar `gvfs`, `gvfs-mtp`, `gvfs-smb`, `gvfs-nfs`) o librerías Rust; no hay plugins `kfileitemaction`, KCMs ni KParts; drag-out de archivos a otras apps y portapapeles de archivos son más limitados; accesibilidad/IME más débiles. Se pierde buena parte de la Fase 4 tal como está definida.

### Opción C — Híbrido: UI Rust (egui) + sidecar C++ KF6

- **A favor:** UI Rust + KIO/Solid/Baloo reales por RPC (JSON/stdin) con un helper C++ chico.
- **En contra:** dos lenguajes y dos procesos; diálogos de conflicto/progreso KIO y DnD entre procesos son trabajo extra; más superficie de bugs. Solo lo elegiría si se exige Rust **y** KIO.

### Recomendación

**Opción A (Qt6 Widgets + KF6 en C++, todo el chrome dibujado con QPainter)** como camino principal: maximiza las features que ya definimos (KDE nativo) y permite copiar la estética del fork sin pelear con el toolkit. **Opción B** tiene sentido si la prioridad es Rust puro y aceptar una capa de sistema propia (UDisks2 + GVfs + XDG) y resignar KIO/KF6 directo. **Opción C** queda como puente si queremos Rust y KIO.

**Decisión pendiente:** confirmar A, B o C. Con eso se elige el esqueleto de proyecto y se pasa a features.

---

## 5. Mockup actualizado

`mockup/index.html` ya usa la estética del fork (tema oscuro normal + claro Road):

- `mockup/vista-este-equipo.png`
- `mockup/vista-carpeta.png` (con ítem seleccionado)
- `mockup/vista-este-equipo-claro.png`


---

## 6. Decisión de stack y esqueleto implementado

**Decidido (18/12/2026): Opción A — Qt6 Widgets + KF6 en C++20, UI custom pintada con QPainter.**

- Build: CMake + Ninja, `Qt6::Widgets`, `Qt6::Svg` (iconos SVG propios), `KF6::Solid`, `KF6::KIOCore`, `KF6::KIOWidgets`, `KF6::CoreAddons`. Se instaló `extra-cmake-modules` (faltaba).
- Código: `src/theme.*` (paleta dark/Road + fuentes + iconos + tamaño), `src/devices.*` (Solid/UDisks2 + `/proc/self/mountinfo`), `src/sidebar.*`, `src/storagetree.*`, `src/dockbar.*`, `src/folderview.*`, `src/mainwindow.*`, `src/main.cpp`; iconos en `resources/icons/` (mismos SVG que el mockup) vía `resources/resources.qrc`.
- Ya funciona:
  - Árbol "Este Equipo" real con Solid: `nvme0n1`, `sda`, `sdb`, `sdc`; particiones con label/fs/tamaño; chips azules de montaje (incluye los 4 montajes btrfs de `nvme0n1p2`: `/`, `/home`, `/var/log`, `/var/cache/pacman/pkg`); grupo USB real (`sdd Cruzer Blade`, `sdd1`, `sdd2` sin montar); MTP/Red con estado vacío; refresco por `Solid::DeviceNotifier` (debounce 450 ms).
  - Sidebar con acceso rápido, secciones, resumen de capacidad y toggle de tema oscuro / Road claro.
  - Navegación local con `KIO::ListJob`: click en un montaje abre su carpeta, quick access (Inicio, Documentos, Descargas, Imágenes, Música, Videos), atrás/adelante/subir, historial, breadcrumb en dock, toggle árbol/grilla, filtro en vivo desde la búsqueda, doble click abre carpetas/archivos (`QDesktopServices::openUrl`), Recientes/Papelera como estados vacíos.
  - CLI: `--theme dark|light`, `--screenshot <archivo>`, `--dump-devices`, ruta posicional.
- Capturas reales de la app: `docs/capturas/app-este-equipo.png`, `app-este-equipo-claro.png`, `app-carpeta.png`.
- Pendiente inmediato (Fase 1): montar/desmontar/expulsar desde la partición (`Solid::StorageAccess::setup/teardown`), abrir con app asociada / "Abrir con" (`KApplicationTrader`), atajos de teclado, ocultos (Ctrl+H), miniaturas (`KIO::PreviewJob`), ordenar/zoom, íconos reales del tema Breeze o mantener set propio, pestañas, y luego Fase 2 (KIO jobs de copia/papelera/undo) y Fase 4 (red/MTP/Baloo).


### Estilos y panel de Opciones (18/12/2026)

- Estilos disponibles: **Claro** (Road), **Oscuro** (Normal), **Translúcido** (paleta oscura con alfa, sin blur) y **Blur** (paleta oscura con alfa + `KWindowEffects::enableBlurBehind(windowHandle(), true)`). **Por defecto: Blur.** Se guarda la elección en `QSettings` (`appearance/style`).
- La ventana se crea con `Qt::WA_TranslucentBackground`; en los estilos opacos las superficies se pintan con alfa 255 y en Translúcido/Blur con colores alfa (fondo ~71%, cards ~85%).
- El switch de tema que estaba abajo en la sidebar se reemplazó por un ítem **Opciones** que abre un panel overlay (`src/optionspanel.*`) con las 4 tarjetas de estilo (preview incluido), se cierra con X, Esc o click fuera, y aplica el estilo al instante.
- CLI: `--theme claro|oscuro|translucido|blur`, `--options`.
- **No verificado en sesión real**: el blur efectivo depende de KWin/compositor; se verificó offscreen que la ventana tiene alfa (canal alfa 182 en Blur, 192 en Translúcido, 255 en opacos) y el cambio de estilos, pero el efecto blur/transparencia real hay que verlo en el escritorio.


### Personalización (18/12/2026)

- **Opacidad por estilo** (slider 20–100 %): se aplica al fondo/superficies del estilo actual y cada estilo guarda su valor (`appearance/opacity_light|dark|translucent|blur`). Defaults: Claro 100, Oscuro 100, Translúcido 78, Blur 71. Cualquier estilo puede quedar translúcido si se baja su opacidad (el blur solo se pide para el estilo Blur).
- **Color de acento**: por defecto sigue al de KDE leyendo `kdeglobals` (`[General] AccentColor`, si no `[Colors:Selection] BackgroundNormal`, si no `QPalette::Highlight`). En Opciones se puede elegir un color propio con `QColorDialog` o volver a "KDE". Afecta barra activa, íconos activos, tags de montaje, barras de discos, foco, chips y el color de las carpetas; `accentBg` se calcula mezclando el acento con el fondo (30 %) como en WinRust.
- Persistencia en `QSettings` (`rexx/archivos`): `appearance/style`, `appearance/opacity_*`, `appearance/accent_system`, `appearance/accent_color`.
- Verificado offscreen con config aislada: lectura de `AccentColor` custom desde `kdeglobals`, acento custom por `QSettings`, opacidad 60 % (alfa 153) y Claro translúcido 72 % (alfa 184).
- Pendiente de probar en escritorio real: blur de KWin y QColorDialog nativo.


### Pestañas de Opciones y ajustes del file manager (18/12/2026)

- `OptionsPanel` ahora tiene pestañas: **Apariencia** (estilos + opacidad + acento), **General** (confirmar antes de eliminar / al vaciar papelera) y **Vistas** (mostrar archivos ocultos, carpetas primero, tamaño de iconos chico/mediano/grande).
- Ajustes en `QSettings` (`rexx/archivos`, prefijo `settings/`): `show_hidden` (default false), `folders_first` (true), `confirm_delete` (true), `confirm_empty_trash` (true), `icon_size` (1 = mediano).
- `MainWindow` aplica los ajustes en el listado KIO (filtra ocultos y ordena), recarga la carpeta al cambiarlos y aplica el tamaño de icono a `FolderView`. `KDirWatch` refresca la carpeta actual al cambiar en disco (debounce 220 ms).
- Atajos nuevos: Alt+Izq/Der/Arriba, Retroceso, F5, Ctrl+F, Ctrl+H (alterna ocultos), Ctrl+Shift+N (crea "Nueva carpeta" con nombre único), Esc limpia la búsqueda.
- Nota: el usuario ya guardó preferencias propias en `~/.config/rexx/archivos.conf` (Blur 60 %, Translúcido 89 %, acento custom #aa5500): los tests propios deben usar `XDG_CONFIG_HOME` aislado para no pisarlas.
