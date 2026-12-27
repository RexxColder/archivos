# Features — Explorador propio (tomando como referencia Dolphin / KDE)

Estado: borrador de definición · 18/12/2026
Stack: **decidido — Qt6 Widgets + KF6 (C++)** con chrome pintado con QPainter (Opción A de `docs/STACK_VISUAL.md`).
Template aprobado en estructura: **árbol "Este Equipo" como panel principal + grilla de iconos + quick access a la izquierda + dock inferior + unidades externas agrupadas por tipo**. La estética se rehízo tomando el lenguaje visual del fork de WinRust (`rust-explorer`, rama `fork` v0.5.16): flat dark `#161618` + azul `#0a84ff`, hairlines, tipografía compacta. Ver `docs/STACK_VISUAL.md`.

---

### Icono propio, ventana de transferencias plana y auto-montaje en fstab (27/12/2026)

- **Ícono propio (`org.rexx.archivos`)**: se dejó de reutilizar `org.kde.dolphin` (leído de `kdeglobals`) en `.desktop` y en `QApplication::setWindowIcon`. Ahora `resources/icons/app.svg` (carpeta naranja) se usa directamente en la ventana principal y en `archivos-transfer`, y `scripts/install-user.sh` instala SVG + PNG 256/128 en `~/.local/share/icons/hicolor/` con `gtk-update-icon-cache`. `tests/kde_default_audit.sh` pasó de 54 a 57 checks verificando `Icon=org.rexx.archivos` y los tres archivos de icono.
- **Rediseño plano de `archivos-transfer`** (`src/transfermain.cpp`): se eliminaron `GlassPanel` translúcido con sheen, blur de KWin y gradientes del `SpeedGraph`. Nuevo panel sólido `pal().card` con borde `lineStrong` (radio 12), encabezado con ícono propio + hairline, filas `DE`/`A` con ícono y ruta elidida, sparkline plano (una sola línea de acento + barra inferior de 7 px), porcentaje en grande y tres fichas planas (Velocidad / Tiempo restante / Archivos), fila de archivo actual y botón Cancelar/Cerrar; mismo comportamiento de cancelación, `--screenshot`, `--auto-close`, `delete` y `trash`.
- **Auto-montaje persistente desde el menú contextual** (`src/fstabmountdialog.*`, `src/mainwindow.cpp`): click derecho sobre una partición sin montar agrega **Agregar auto montaje…** (además de Montar/Desmontar/Ocultar). Abre un diálogo plano que detecta UUID/FSTYPE/label con `lsblk`/`blkid`, sugiere `/mnt/<etiqueta>`, precarga una entrada existente en `/etc/fstab` si la hay, permite editar dispositivo (UUID o `/dev`), punto de montaje (con selector de carpeta), sistema de archivos, opciones, `dump`/`pass`, muestra vista previa de la línea y valida rutas/duplicados. Al guardar escribe con `sudo -n` (o `pkexec`), hace backup `/etc/fstab.bak-archivos-*`, crea el directorio y monta si se pidió. `ARCHIVOS_FSTAB` permite probar sin tocar `/etc/fstab`; `fstab-dialog-test` 20/20 OK.
- **Verificación**: build completo con CMake/Ninja; `fstab-dialog-test` 20/20, `medios-virtuales-test` 57/57, `iso-manager-test` 108/108, auditoría KDE 57/57; captura `--screenshot` de `archivos-transfer` sin errores.

## 1. Qué hace Dolphin para KDE (inventario de referencia)

Dolphin es el gestor de archivos oficial de KDE Plasma, pero **no implementa casi nada de acceso a archivos por su cuenta**: es una interfaz Qt/KF6 apoyada en el ecosistema KDE.

- **KIO**: protocolos (`file://`, `sftp://`, `smb://`, `mtp://`, etc.), listado (`KDirLister`), operaciones (copy/move/delete/trash), deshacer, papelera, miniaturas, service menus, lugares.
- **Solid / UDisks2**: discos, particiones, montaje/desmontaje/expulsión, hotplug.
- **Baloo / KFileMetaData**: índice de búsqueda, etiquetas, rating, comentarios, columnas extra.
- **KParts / KPluginFactory**: panel de terminal (Konsole part) y exportar a Dolphin como parte embebible (`dolphinpart`).
- **KConfig / KConfigXT / KCMUtils**: toda la configuración, con páginas dentro de *Configuración del sistema*.
- **KXmlGui / KI18n / KDBusService / KNotification / KCrash**: ventana, acciones, atajos, traducciones, instancia única, integración con el escritorio.

### 1.1 Ventana, pestañas y navegación

| Feature | Cómo lo hace (KDE) | Ref. en Dolphin |
|---|---|---|
| Atrás / adelante / subir / inicio / parar / recargar, historial | `KStandardAction`, historial por pestaña; click del medio en historial abre pestaña nueva | `dolphinmainwindow.cpp`, `dolphinviewcontainer.cpp` |
| Pestañas | nueva, cerrar, deshacer cierre, menú de pestañas cerradas recientes, recordar pestañas al abrir, barra de pestañas siempre visible, abrir al final | `dolphintabwidget.*`, `dolphinrecenttabsmenu.*`, `dolphintabbar.*` |
| Vista dividida (split) | dos paneles, activo/inactivo, copiar/mover al panel inactivo, enfocar el otro, sacar a ventana, mover a pestaña, "stash" (master) | `dolphintabpage.*`, `dolphinmainwindow.cpp` |
| Barra de ubicación | modo migas (breadcrumb) o editable, menú de workers KIO, ícono de lugares, copiar/pegar ruta, mostrar ruta completa | `dolphinurlnavigator.*`, `dolphinurlnavigatorscontroller.*` |
| Ventana única / línea de comandos | `--select`, `--split`, `--new-window`, `--sudo/--admin`, `--daemon`, URLs posicionales; restauración de sesión | `main.cpp` |
| Integración D-Bus | `org.freedesktop.FileManager1`: `ShowFolders`, `ShowItems`, `ShowItemProperties`, `SortOrderForUrl` (lo usan Firefox, Telegram, etc. para "mostrar en carpeta") | `dbusinterface.*` |
| Panel de carpetas | árbol de directorios en panel lateral, con "limitar al home" | `panels/folders/folderspanel.cpp` |
| Vista de columnas | navegación jerárquica al estilo Finder | `views/dolphincolumnsview.cpp` |

### 1.2 Vistas y presentación

| Feature | Cómo lo hace (KDE) | Ref. en Dolphin |
|---|---|---|
| 4 modos de vista | Iconos, Compacta, Detalles, Columnas | `views/dolphinview.cpp`, `views/dolphinviewactionhandler.cpp` |
| Detalles configurable | columnas configurables, ancho automático/manual, padding, reordenar columnas, carpetas expandibles en árbol | `kitemviews/*`, `settings/viewpropertiesdialog.*` |
| Orden y agrupación | por nombre/tamaño/fecha/tipo/rating/tags…, carpetas primero, ocultos al final, agrupar en todos los modos | `dolphinviewactionhandler.cpp` |
| Información adicional | tamaño, fechas, tipo, rating, tags, comentario, ruta, permisos, dueño, grupo, destino de enlace… + metadatos Baloo (documento, imagen, audio, video) | `kitemviews/kfileitemmodelrolesupdater.*`, `kbaloorolesprovider.*` |
| Miniaturas / previews | `KIO::PreviewJob` con plugins thumbnailer; tamaño de preview y plugins habilitables por tipo | `kitemviews/kfileitemmodelrolesupdater.cpp`, `settings/interface/previewssettingspage.cpp` |
| Zoom | slider y acciones de zoom; tamaño de ícono/texto | `views/zoomwidgetaction.*`, `zoomlevelinfo.*` |
| Propiedades de vista | por carpeta o globales; diálogo de estilo de vista; restaurar defaults | `settings/viewpropertiesdialog.*`, `settings/viewmodes/*` |
| Ocultos y filtro | mostrar ocultos; barra de filtro con Texto plano / Glob / Regex, distinguir mayúsculas, mantener filtro al cambiar de carpeta | `filterbar/filterbar.cpp`, `kfileitemmodelfilter.*` |
| Tooltips | tooltip con vista previa + metadatos (Baloo opcional) | `views/tooltips/tooltipmanager.cpp` |
| Modo selección | barra inferior tipo modo táctil con acciones (copiar/mover al otro panel, etc.) | `selectionmode/*` |
| Barra de estado | conteo, selección, espacio libre del montaje actual, slider de zoom, menú de uso de disco | `statusbar/dolphinstatusbar.cpp`, `statusbarspaceinfo.cpp`, `diskspaceusagemenu.cpp` |
| Renombrar en línea | edición inline para un archivo (si está activado en ajustes) | `views/dolphinview.cpp` |

### 1.3 Operaciones de archivos

| Feature | Cómo lo hace (KDE) | Ref. en Dolphin |
|---|---|---|
| Nuevo | carpeta, subcarpeta, archivo desde plantillas (`KNewFileMenu`) | `dolphinnewfilemenu.*`, `dolphinviewactionhandler.cpp` |
| Abrir | según preferencia de click simple/doble del sistema; `KIO::OpenUrlJob` / `ApplicationLauncherJob`; "Abrir con" vía `KApplicationTrader` | `dolphinviewcontainer.cpp`, `dolphincontextmenu.cpp` |
| Cortar / copiar / pegar | portapapeles KIO + jobs (`KIO::CopyJob`, `PasteJob`); "duplicar aquí"; "copiar ubicación"; barra de pegado | `views/dolphinview.cpp`, `dolphinviewactionhandler.cpp` |
| Renombrar | inline para uno; `KIO::RenameFileDialog` (incluye renombrado por lotes con `#`); aviso al cambiar extensión | `views/dolphinview.cpp`, `kitemviews` |
| Papelera / eliminar | `KIO::DeleteOrTrashJob` + `AskUserActionInterface`; restaurar desde papelera; vaciar papelera; KCM de papelera embebido | `views/dolphinview.cpp`, `trash/dolphintrash.cpp`, `settings/trash/*` |
| Deshacer / rehacer | `KIO::FileUndoManager` (copiar, mover, renombrar, papelera) | `dolphinmainwindow.cpp` |
| Drag & drop | dentro/fuera de la app con `KIO::DropJob`; copiar/mover/enlazar; soltar sobre Lugares; soltar en otras apps | `views/draganddrophelper.cpp` |
| Menú contextual | `KFileItemActions` (service menus `.desktop` y plugins `kfileitemaction`); plugins propios: Ocultar, Mover a nueva carpeta, Definir icono de carpeta | `dolphincontextmenu.cpp`, `itemactions/*` |
| Propiedades | diálogo `KPropertiesDialog` (permisos, dueño, fechas, tipo, etc.) | `views/dolphinviewactionhandler.cpp` |
| Herramientas | comparar con Kompare; uso de disco con Filelight; abrir terminal / terminal aquí con Konsole; cambiar encoding remoto; KFind | `dolphinmainwindow.cpp`, `dolphinremoteencoding.*` |
| Modo administrador | `admin://` vía kio-admin, con barra de advertencia (`--sudo/--admin`) | `admin/workerintegration.cpp`, `dolphinviewcontainer.cpp` |
| Archivos comprimidos | navegar dentro de archivos con worker archive de KIO (`BrowseThroughArchives`, `KProtocolInfo::archiveMimetypes`); extraer con Ark | `dolphinviewcontainer.cpp`, `settings/*.kcfg` |
| Enlaces simbólicos | crear enlace al soltar con modificador; mostrar destino / seguir enlace | `draganddrophelper.cpp`, `views/dolphinviewactionhandler.cpp` |

### 1.4 Búsqueda, filtros y metadatos

| Feature | Cómo lo hace (KDE) | Ref. en Dolphin |
|---|---|---|
| Buscar (Ctrl+F) | carpeta actual y subcarpetas o "En todos lados"; busca nombres y contenido | `search/*` |
| Búsqueda simple (sin índice) | workers KIO `filenamesearch` + lectura de archivos; no requiere preparación | `search/dolphinquery.cpp` |
| Búsqueda indexada | Baloo (`baloosearch`); filtros por tipo de archivo, fecha de modificación, rating, tags | `search/dolphinquery.cpp`, `search/selectors/*` |
| Guardar búsqueda | se guarda como lugar en el panel de Lugares | `search/bar.cpp`, `panels/places/*` |
| KFind | botón para instalar/abrir KFind con búsqueda avanzada | `dolphinmainwindow.cpp` |
| Etiquetas / rating / comentarios | `Baloo::FileMetaDataWidget`, `KFileMetaData::UserMetaData`; panel de información y tooltips | `panels/information/*`, `views/tooltips/*` |
| Búsqueda sin Baloo | compilación opcional (`HAVE_BALOO`); degrada a búsqueda simple | `CMakeLists.txt`, `src/CMakeLists.txt` |

### 1.5 Almacenamiento, dispositivos y red

| Feature | Cómo lo hace (KDE) | Ref. en Dolphin |
|---|---|---|
| Panel de Lugares | `KFilePlacesModel` (bookmarks compartidos con los diálogos de archivos de KDE), recientes, búsquedas guardadas, red; agregar/editar/ocultar/borrar, reordenar por drag & drop | `panels/places/placespanel.cpp`, `dolphinplacesmodelsingleton.*` |
| Discos y particiones | Solid (`Solid::Block`, `StorageDrive`, `StorageVolume`) sobre UDisks2: etiqueta, fs, tamaño, UUID, bus, removible/hotplug | `panels/places/placespanel.cpp`, `dolphinmainwindow.h` |
| Montar / desmontar / expulsar | `Solid::StorageAccess::setup()` / `teardown()`, `teardownRequested`; montar al hacer click en el lugar; `Solid::DeviceNotifier` para cambios | `panels/places/placespanel.cpp`, `dolphinmainwindow.cpp` |
| Protocolos remotos | workers KIO: sftp, smb, nfs, ftp, remote, mtp, afc (iOS), obexftp/bluetooth, admin, archive, etc. | kio / kio-extras |
| MTP / cámaras | worker `mtp://` + `Solid::PortableMediaPlayer` / `Camera` | kio-extras (`mtp.so`), Solid |
| Red | `remote:/` (descubrimiento de recursos), smb/sftp/nfs/ftp; credenciales gestionadas por KIO | kio-extras |
| Espacio libre / uso de disco | `MountPointObserver`, `SpaceInfoObserver`, `DiskSpaceUsageMenu` → Filelight | `statusbar/*` |
| kio-fuse | monta URLs remotas como FUSE para apps que no entienden KIO (opcional del sistema) | externo (`kio-fuse`) |

### 1.6 Paneles

| Panel | Qué hace | KDE / Ref. |
|---|---|---|
| Lugares | acceso rápido a bookmarks, recientes, búsquedas, red y dispositivos | `KFilePlacesModel`, `panels/places/*` |
| Información | preview grande + metadatos del ítem seleccionado/hover; editar tags, rating, comentarios; reproductor de audio/video; formato de fecha | `Baloo::FileMetaDataWidget`, `KFileMetaData`, QtMultimedia, `panels/information/*` |
| Carpetas | árbol de directorios para navegar; limitar al home; renombrar inline | `panels/folders/folderspanel.cpp` |
| Terminal | embebe Konsole (`konsolepart`) vía KParts/KPluginFactory; sincroniza directorio con la vista; solo local; avisa si hay programa corriendo al cerrar | `panels/terminal/terminalpanel.cpp` |
| Personalización | bloquear/desbloquear, mover y reacomodar paneles (dock widgets) | `dolphinmainwindow.cpp`, `LockPanels` |

### 1.7 Integración con KDE, plugins y sistema

| Integración | Detalle | Ref. |
|---|---|---|
| Ecosistema KIO | Url navigator, KDirLister, jobs con UI delegate, clipboard, undo manager, preview, lugares, diálogos de renombre/errores, trash | transversal |
| KXmlGui / acciones | menús, toolbars configurables, `KStandardAction`, atajos, `KHamburgerMenu`, esquema de color de ventana | `dolphinui.rc`, `dolphinmainwindow.cpp` |
| Configuración | KConfigXT (`*.kcfg`), propiedades de vista por carpeta (`.directory`), páginas de ajustes | `settings/*` |
| KCM en Configuración del sistema | `kcm_dolphingeneral`, `kcm_dolphinviewmodes` | `settings/kcm/*`, `src/CMakeLists.txt` |
| Instancia única y escritorio | `KDBusService`, `org.freedesktop.FileManager1`, `plasma-dolphin.service` (modo `--daemon`), `org.kde.dolphin.desktop` | `main.cpp`, `dbusinterface.*`, `plasma-dolphin.service.in` |
| KParts | exporta `dolphinpart` (`KParts::ReadOnlyPart`) instalado en `kf6/parts` para ser embebido; consume `konsolepart` | `dolphinpart.*`, `panels/terminal/*` |
| Service menus y plugins | `.desktop` en `servicemenus`, plugins `kfileitemaction`; instalar con PackageKit; descargar con KNewStuff (`servicemenu.knsrc`); activar/desactivar por tipo | `settings/contextmenu/*`, `itemactions/*` |
| Control de versiones | interfaz `KVersionControlPlugin` (`dolphin/vcs`); plugins externos en repo `dolphin-plugins` (Git, Mercurial, Subversion, etc.): emblemas, acciones de menú, página de ajustes | `views/versioncontrol/*` |
| Notificaciones / crash / i18n | `KNotification`, `KCrash`, `KI18n` (+ po), documentación KDocTools | `CMakeLists.txt` |
| Telemetría | `KUserFeedback` opcional (opt-in) | `userfeedback/*` |
| Accesibilidad | implementación accesible propia para las vistas (`kitemviews/accessibility/*`) | `src/CMakeLists.txt` |
| Frameworks requeridos | KCMUtils, NewStuff, CoreAddons, I18n, DBusAddons, Bookmarks, Config, KIO, Parts, Solid, IconThemes, Completion, TextWidgets, Notifications, Crash, WindowSystem, WidgetsAddons, Codecs, GuiAddons, ColorScheme; opcionales: UserFeedback, KFileMetaData (requerido en la práctica para metadatos), Baloo/BalooWidgets, PackageKitQt6, QtMultimedia | `CMakeLists.txt` |

---

## 2. Nuestro explorador: definición de features

### 2.1 Principios de producto

1. **La ventana principal es "Este Equipo"**: árbol de almacenamiento arriba ("Este equipo" → discos → particiones con etiqueta y **montaje resaltado**).
2. **Unidades externas abajo**, en árboles separados por tipo: **USB**, **MTP**, **Red** (por nombre/modelo y tipo de dispositivo).
3. **Al entrar a una ubicación**, el panel principal pasa a la **grilla de iconos** de la carpeta; la barra inferior mantiene ruta, navegación, búsqueda y toggle árbol/grilla.
4. **Quick access** en la barra izquierda (Inicio, Recientes, Documentos, Descargas, Imágenes, Música, Videos, Papelera) + resumen de capacidad + tema.
5. **Barra superior eliminada**: todo el control de navegación vive en un **dock inferior** esbelto.
6. **Aprovechar KDE donde exista** (KIO, Solid/UDisks2, Baloo, service menus, KCM) en lugar de reinventar protocolos; el stack concreto se decide más adelante.
7. **Estética nueva** (pendiente): el layout del mockup se conserva; el sistema visual se rediseña.

### 2.2 Fases

Leyenda de prioridad: **P0** = imprescindible para cerrar la fase · **P1** = importante · **P2** = deseable / después.

#### Fase 0 — Shell visual y UX base (template aprobado, estética a rehacer)

| ID | Feature | Prioridad | Notas / Dolphin |
|---|---|---|---|
| UI-01 | Ventana única "Este Equipo" con árbol de almacenamiento como panel principal | P0 | mockup OK |
| UI-02 | Sidebar de acceso rápido + resumen de capacidad + tema claro/oscuro | P0 | mockup OK |
| UI-03 | Dock inferior: atrás/adelante/subir, ruta, búsqueda, toggle árbol/grilla | P0 | mockup OK |
| UI-04 | **Nuevo sistema visual** (reemplaza la estética del mockup) | P0 | pendiente de dirección |
| UI-05 | Estados completos: hover, focus, selección, vacío, carga, error, toasts; foco por teclado visible | P0 | |
| UI-06 | Iconografía e integración con tema de iconos del sistema | P1 | KIconThemes |
| UI-07 | Atajos de teclado visibles/descubribles y accesibilidad básica | P1 | |

#### Fase 1 — MVP local: "andar por el equipo"

| ID | Feature | Prioridad | Cómo / KDE de referencia |
|---|---|---|---|
| NAV-01 | Árbol real de discos internos: nombre kernel (`sda`, `nvme0n1`…), modelo, capacidad, bus (SATA/NVMe/USB); filtrar `zram`, swap, loop, rom | P0 | Solid (`Block`, `StorageDrive`) / UDisks2; `lsblk` como debug |
| NAV-02 | Particiones por disco: dispositivo (`sda1`), etiqueta/nombre, fs, tamaño, UUID; **chips de montaje resaltados** (varios por partición, ej. btrfs `/`, `/home`, `/var/log`); estado "sin montar" | P0 | Solid `StorageVolume` + `StorageAccess` |
| NAV-03 | Montar / desmontar / expulsar desde la partición; refresco en vivo (hotplug) | P0 | `StorageAccess::setup()/teardown()`, `Solid::DeviceNotifier` |
| NAV-04 | Grupo **USB** real (extraíbles/removibles) y grupos **MTP** y **Red** con estado vacío/detección | P0 | USB con Solid; MTP/Red completos en Fase 4 |
| NAV-05 | Quick access real: Inicio, Documentos, Descargas, Imágenes, Música, Videos (XDG), Recientes, Papelera | P0 | `QStandardPaths`; luego `KFilePlacesModel` |
| NAV-06 | Navegar carpetas: entrar/salir, atrás/adelante/subir, historial, breadcrumb en dock, contador de elementos | P0 | KDirLister / KIO |
| NAV-07 | Grilla de iconos: icono por tipo MIME, nombre, selección simple/múltiple, doble click/Enter, ordenar por nombre/fecha/tamaño, mostrar ocultos, zoom básico | P0 | KFileItem, KIconThemes, PreviewJob (F2) |
| NAV-08 | Abrir archivos con la app asociada y menú "Abrir con" | P0 | `KIO::OpenUrlJob`, `KApplicationTrader`, `KFileItemActions` |
| NAV-09 | Filtro/búsqueda instantánea por nombre en la carpeta actual | P0 | filtro local; búsqueda global en F4 |
| NAV-10 | Atajos base: Ctrl+C/X/V, F2, F5, Supr, Ctrl+F, Alt+←/→/↑, Backspace, Enter, Esc, Ctrl+A, Ctrl+H | P0 | `KStandardAction` / QShortcut |
| NAV-11 | Estados de error: sin permisos, ruta inexistente, desconectado, Unicode/rutas largas | P0 | |
| NAV-12 | Miniaturas en la grilla (imágenes/video/PDF) y tooltips básicos | P1 | `KIO::PreviewJob` |
| NAV-13 | Abrir ubicación desde CLI (`explorador /ruta`), instancia única | P1 | `KDBusService` |

#### Fase 2 — Operaciones de archivos

| ID | Feature | Prioridad | Cómo / KDE de referencia |
|---|---|---|---|
| OPS-01 | Cortar/copiar/pegar con jobs, diálogo de conflictos, progreso y errores | P0 | KIO CopyJob/PasteJob, job UI delegate |
| OPS-02 | Drag & drop interno, desde/hacia otras apps, hacia quick access y particiones; copiar/mover/enlazar | P0 | `KIO::DropJob` |
| OPS-03 | Renombrar: inline (1 ítem) y diálogo; renombrado por lotes (`#`) | P0 | `KIO::RenameFileDialog`, advertencia de extensión |
| OPS-04 | Nuevo: carpeta, subcarpeta, archivo; duplicar aquí; copiar ubicación | P0 | `KNewFileMenu` y plantillas |
| OPS-05 | Mover a papelera / eliminar; vaciar papelera; ver/restaurar papelera | P0 | `KIO::DeleteOrTrashJob`, worker trash |
| OPS-06 | Deshacer / rehacer operaciones | P0 | `KIO::FileUndoManager` |
| OPS-07 | Propiedades: tamaño, permisos, dueño, fechas, tipo, destino de enlace | P0 | `KPropertiesDialog` |
| OPS-08 | Menú contextual completo + "Abrir con" + service menus `.desktop` | P0 | `KFileItemActions` |
| OPS-09 | Plugins propios estilo Dolphin: Ocultar archivo, Mover a nueva carpeta, Definir icono de carpeta | P1 | `kfileitemaction` |
| OPS-10 | Progreso de trabajos en la UI (dock/barra) + notificaciones al terminar | P1 | `KJobWidgets`, `KNotification` |
| OPS-11 | Crear enlace simbólico; mostrar destino de enlace | P1 | Drag&drop / menú contextual |
| OPS-12 | Confirmaciones configurables (muchos archivos, borrado permanente, etc.) | P1 | KConfigXT |

#### Fase 3 — Vistas y organización

| ID | Feature | Prioridad | Cómo / KDE de referencia |
|---|---|---|---|
| VIEW-01 | Vista Lista/Detalles (columnas nombre, tamaño, fecha, tipo; ordenar; carpetas expandibles) | P1 | kitemviews / KFileItem |
| VIEW-02 | Vista Compacta y/o Columnas (según feedback) | P2 | Dolphin view modes |
| VIEW-03 | Agrupación, carpetas primero, ocultos al final, información adicional configurable | P1 | |
| VIEW-04 | Propiedades de vista por carpeta o globales; diálogo de estilo de vista; restaurar defaults | P1 | KConfigXT / `.directory` |
| VIEW-05 | Barra de filtro avanzada: texto plano / glob / regex, mayúsculas, mantener al cambiar carpeta | P1 | |
| VIEW-06 | Panel de información: preview grande + metadatos; tags/rating/comentarios (si hay Baloo); reproductor | P2 | `Baloo::FileMetaDataWidget`, QtMultimedia |
| VIEW-07 | Panel de carpetas (árbol de directorios) | P2 | |
| VIEW-08 | Pestañas (nueva/cerrar/deshacer cierre/recordar) | P1 (a confirmar) | `DolphinTabWidget` |
| VIEW-09 | Vista dividida (dos paneles, copiar/mover al otro) | P2 (a confirmar) | `DolphinTabPage` split |
| VIEW-10 | Barra de estado con espacio libre del montaje actual, zoom y panel de trabajos | P1 | `statusbar/*` |
| VIEW-11 | Modo selección táctil y accesibilidad | P2 | `selectionmode/*` |

#### Fase 4 — Ecosistema KDE: red, dispositivos, búsqueda y sistema

| ID | Feature | Prioridad | Cómo / KDE de referencia |
|---|---|---|---|
| KDE-01 | Red: sftp, smb, nfs, ftp; `remote:/`; grupo **Red** del bottom con ubicaciones; encoding remoto | P1 | workers KIO |
| KDE-02 | MTP / cámaras / iOS (afc): grupo **MTP** con nombre/modelo; navegación `mtp://`; expulsar | P1 | worker mtp, `Solid::PortableMediaPlayer`/`Camera` |
| KDE-03 | Búsqueda global: Baloo si está indexado + fallback búsqueda simple (nombres y contenido); filtros tipo/fecha/rating/tags; guardar búsqueda en quick access; KFind | P1 | `baloosearch`, `filenamesearch`, `Baloo::Query` |
| KDE-04 | Etiquetas, rating y comentarios en info panel/tooltips | P2 | `KFileMetaData`, Baloo |
| KDE-05 | Lugares compartidos (`KFilePlacesModel`): agregar/editar/ocultar/ordenar; sincroniza con diálogos KDE | P2 | KIO |
| KDE-06 | Service menus: administrar/instalar/desinstalar (PackageKit), descargar (KNewStuff), menú contextual configurable por tipo | P2 | KFileItemActions, KNSWidgets |
| KDE-07 | Herramientas: abrir terminal / terminal aquí, panel terminal (Konsole part), comparar (Kompare), uso de disco (Filelight), extraer/comprimir (Ark), navegar archivos comprimidos | P2 | KParts, KService |
| KDE-08 | Modo administrador `admin://` con barra de advertencia | P2 | kio-admin |
| KDE-09 | KCM en Configuración del sistema + KConfigXT (General, Vistas, Navegación, Confirmaciones, Menú contextual, Papelera, Previews) | P2 | KCMUtils |
| KDE-10 | Integración de sistema: `org.freedesktop.FileManager1` D-Bus, CLI completo, servicio systemd, restaurar sesión/pestañas, i18n, KCrash, notificaciones | P2 | KDBusService |
| KDE-11 | Exportar el explorador como KParts (embebible en Konqueror/KDevelop) | P2 (largo plazo) | `dolphinpart` |
| KDE-12 | Plugins VCS (Git/Hg/SVN): emblemas, menú, página de ajustes | P2 (futuro) | `dolphin-plugins` |

#### Aportes del fork WinRust (rust-explorer v0.5.16) a tener en cuenta

| ID | Feature | Fase sugerida | Notas |
|---|---|---|---|
| FORK-01 | Quick access con pin/unpin y reordenar por drag & drop | Fase 1/2 | el fork lo guarda en un archivo de texto |
| FORK-02 | "Este equipo" como grilla de unidades: tag con letra/dispositivo + "X libres de Y" + barra de uso (roja > 90 %) | Fase 1 | nuestro panel principal es árbol; se puede ofrecer también como vista grilla |
| FORK-03 | Propiedades propias: tamaño de carpeta calculado en worker, barra usado/libre de discos, fechas, atributos | Fase 2 | alternativa a `KPropertiesDialog` |
| FORK-04 | Papelera como vista dedicada: Restaurar, Vaciar, eliminar permanente si la papelera falla, iconos reales | Fase 2 | |
| FORK-05 | Copias/movimientos con progreso detallado: velocidad, ETA, archivos, gráfico de 30 s, pin del toast | Fase 2 | |
| FORK-06 | Menú contextual propio oscuro (íconos, atajos, submenús) | Fase 2 | en KDE se combina con `KFileItemActions`/service menus |
| FORK-07 | Selector "Abrir con" propio + recordar elección + examinar ejecutable | Fase 2 | |
| FORK-08 | Ojo de archivos ocultos en la barra (mismo estado que Ctrl+H) | Fase 1 | |
| FORK-09 | Tabs en la fila de título con glifo de ubicación y subrayado de acento | Fase 3 | reemplaza/complementa propuesta de pestañas |
| FORK-10 | Agrupar por fecha (Hoy, Ayer, Esta semana…) + cabeceras de grupo en color de acento | Fase 3 | |
| FORK-11 | Comprimir a ZIP multi-núcleo / extraer ZIP y 7z / abrir `.zip` como carpeta | Fase 3/4 | |
| FORK-12 | Búsqueda estilo "Alt+Espacio / ? términos" en la barra; "Mostrar en carpeta" desde otras apps | Fase 4 | en Linux: Baloo + D-Bus `FileManager1` |
| FORK-13 | Caché de discos con deadline (un USB/red muerta no congela la UI) | Fase 1 | patrón de robustez obligatorio |
| FORK-14 | Miniaturas y grid de 48 px, filas de 36 px, selección wash blanquecino + marcador | Fase 1/3 | ya aplicado al mockup |

#### Fuera de alcance por ahora

- Menubar tradicional + hamburger menu + toolbar configurable (en nuestro diseño manda el dock inferior + menú contextual + diálogo de ajustes).
- Telemetría (`KUserFeedback`), telemetría opt-in.
- Multiplataforma Windows/macOS, sincronización en nube, reproductor multimedia completo.
- Compatibilidad binaria con plugins de Dolphin (sí compatibilidad de service menus `.desktop`).

---

## 3. Diferencias con Dolphin (nuestro ángulo)

| Tema | Dolphin | Nuestro explorador |
|---|---|---|
| Home / pantalla principal | Última carpeta / home; lugares en panel | Siempre "Este Equipo": árbol de almacenamiento como panel principal |
| Dispositivos | Panel de Lugares + devices | Árbol dedicado disco → partición → montaje resaltado, con capacidad y etiqueta; externos agrupados por tipo (USB/MTP/Red) abajo |
| Barra de herramientas | Superior (toolbar + menubar/hamburger) | Dock inferior flotante con navegación, ruta, búsqueda y vista |
| Sidebar | Panel de Lugares (completo, configurable) | Acceso rápido limpio + resumen de capacidad |
| Navegación de carpetas | Iconos/Compacta/Detalles/Columnas | Grilla de iconos como vista principal; detalles/compacta más adelante |
| Ecosistema | KIO/Solid/Baloo/service menus/KCM | Mismos estándares cuando sumen; sin copiar la UI de Dolphin |

---

## 4. Decisiones abiertas (para cerrar features y pasar a estética/stack)

1. **Estética**: definir la nueva dirección visual (el template se mantiene; el look actual se descarta).
2. **Stack** (se decide al final): si vamos por Qt6 Widgets + KF6, las integraciones KDE de Fase 4 salen casi directas (KIO/Solid/Baloo); si no, habría que implementar capa propia (UDisks2 por D-Bus, GVfs/FUSE para MTP/red, etc.). Recomendación preliminar: Qt6 + KF6.
3. **Pestañas y vista dividida**: ¿las queremos en el MVP o más adelante? (hoy el mockup es una sola vista).
4. **Vistas extra**: ¿grilla + detalles alcanza, o también compacta/columnas?
5. **Búsqueda**: ¿Baloo activo en tu equipo? Si no, ¿alcanza búsqueda simple por nombre/contenido al inicio?
6. **Panel de información / terminal / árbol de carpetas**: ¿entran como paneles opcionales o quedan fuera?
7. **Alcance de Fase 1**: ¿solo visualizar/navegar/montar, o ya incluir copiar/mover/papelera?
8. **Nombre del proyecto** (el mockup usa "Archivos" como placeholder).
9. **Compatibilidad**: ¿service menus `.desktop` de KDE completos desde el inicio o recién en Fase 4?
10. **MTP/Red**: probar con dispositivos reales; en este equipo ya están los workers `mtp.so`, `smb.so`, `sftp.so`, `nfs.so`, `ftp.so` de kio-extras y `udisks2` 2.12.1.


---

## Estado de implementación (18/12/2026) — integración de subagentes + extras

Completado y compilando:
- **F1/F2/F3 base**: árbol real Solid, auto-montaje/unmount, grilla con grilla custom, multi-selección + teclado, orden, tamaño de iconos, ocultos, filtro, quick access, recientes, KDirWatch, dirección editable (Ctrl+L), atajos.
- **Transferencias**: `TransferEngine` (KIO copy/move/duplicate/paste en cola, cancelación, portapapeles interno + sistema), `TransferMonitor` (progreso tiempo real: %/bytes/velocidad/ETA/read-write/archivo actual, pin/cancelar, KNotification), drag & drop en FolderView.
- **Contexto**: `ContextMenu` (QSS paleta), `PropertiesDialog` (tamaño async), `BatchRenamer`/`BatchRenameDialog` (patrón `#`, extensión, colisiones, rollback), "Abrir con" vía KApplicationTrader + ApplicationLauncherJob.
- **Papelera**: `TrashManager` (XDG home + volumen externo, restore/empty/sync no destructivo, señales), `TrashView` (grupos Sistema/Externo, Restaurar/Eliminar/Vaciar/Sincronizar, confirmaciones), borrado conectado al menú/atajos + confirmación.
- **Opciones**: pestañas Apariencia / General / Vistas; estilos + opacidad por estilo + acento KDE/custom; confirmaciones; ocultos; carpetas primero; tamaño iconos.
- **Pruebas de módulos** (integradas al código principal): `test_context` 30/30, `transfer_test` 45/45, `mount_smoke` 28/28, `trash_tests` 174/174; smoke app offscreen y páginas Opciones/Papelera/árbol verificadas con capturas.

Pendiente / no verificado (para próximas iteraciones):
- Pruebas interactivas reales en KDE Wayland: blur de KWin, diálogos KIO de conflicto, polkit de montaje, QColorDialog, notificaciones, DnD externo real.
- Undo/redo global (KIO::FileUndoManager), pestañas/split view, vista detalles/lista, miniaturas, panel de información, protocolos remotos en la UI (la dirección editable hoy valida carpetas locales), MTP/Red reales, Baloo, service menus `.desktop`.
- `TrashManager::sync()` solo informa inconsistencias (no repara huérfanos); escaneo de papelera sincrónico.
- Copia con `readBps`/`writeBps` = velocidad (KIO no separa lectura/escritura).


### MTP y auto-refresh (18/12/2026)

- Detección de teléfonos/reproductores MTP vía `Solid::DeviceInterface::PortableMediaPlayer` (`supportedProtocols` incluye `mtp`) → `DeviceSnapshot::externalMtp`, mostrados en el grupo **MTP** de Unidades externas (nombre + fabricante; click abre `mtp:/<nombre>`).
- Navegación MTP real con KIO (`kio-extras` `mtp.so` + `kmtpd`): el listado de la raíz del dispositivo y de sus carpetas (ej. "Almacenamiento interno compartido") usa `KIO::ListJob`; doble click entra en carpetas remotas, atrás/subir maneja URLs `mtp:/...`, y abrir archivos remotos usa `KIO::OpenUrlJob`. También se habilitó Ctrl+L para URLs KIO (`mtp:/...`, `sftp://`, `smb://`, etc.) y el listado remoto en general.
- Auto-refresh: `Solid::DeviceNotifier::deviceAdded/Removed` (debounce 450 ms) + timer de respaldo que sondea sólo MTP cada 2,5 s (por si el teléfono cambia de modo USB→MTP sin evento) + refresco al activar la ventana.
- Verificado con un teléfono Android real conectado en modo MTP: aparece en el grupo MTP del árbol, abre `mtp:/<dispositivo>`, lista "Almacenamiento interno compartido" y muestra sus elementos (carpetas DCIM/Download/etc. + archivos). Captura: `docs/capturas/app-este-equipo.png`.
- Operaciones de escritura/borrado/renombre/propiedades sobre MTP quedan deshabilitadas o con aviso (sólo lectura/navegación y copiar desde MTP vía KIO).


### Partición Sistema/Boot y particiones ocultas (18/12/2026)

- La partición montada en `/` se muestra como **Sistema**, se ordena primera dentro de su disco (`rank 0`) y se pinta con **borde completo en color de acento** (1,5 px). La partición montada en `/boot` se etiqueta **Boot** y va segunda (`rank 1`); el resto sigue orden natural por nombre de dispositivo. También se usa la etiqueta Sistema/Boot al abrir su montaje (título de carpeta).
- Menú contextual de partición: **Ocultar partición** / **Desocultar partición** (cuando se está mostrando una oculta). Menú contextual en disco/vacío: **Mostrar particiones ocultas (N)** (modo peek: se dibujan atenuadas y se pueden desocultar) y **Desocultar todas (N)**. Se persiste en `QSettings` (`settings/hidden_partitions`, clave = UDI o dev). Si todas las particiones de un disco están ocultas, la tarjeta del disco muestra “1 partición oculta” / “N particiones ocultas”.
- Verificado offscreen: `Sistema`/`Boot` con borde y orden; `sdb1` oculto (tarjeta con aviso). Pendiente probar clic derecho/peek en escritorio real.


### Sidebar: Papelera arriba, Este equipo colapsable con unidades montadas (18/12/2026)

- **Papelera** pasó arriba de todo (antes de ACCESO RÁPIDO), con estado activo propio.
- Sección **ESTE EQUIPO** ahora es un encabezado colapsable (chevron; estado persistido en `settings/sidebar_team_expanded`, default abierto). Dentro: ítem "Este equipo" (raíz) + solo las **unidades montadas** (particiones con montaje) mostradas como filas con ícono de disco, etiqueta (Sistema/Boot/Datos/…), dev (`sda1`), barra de uso (acento; roja > 90 %) y texto "X GB libres · Y GB usados" calculado con `QStorageInfo` en `refreshDevices()` (se actualiza con hotplug/montaje/desmontaje). Click en una unidad navega a su punto de montaje y queda resaltada la unidad más profunda que contiene la carpeta actual.
- Si el contenido excede el alto (ventanas chicas o muchas unidades) la lista scrollea con la rueda y muestra un indicador fino; footer de capacidad/opciones fijo.
- Captura: `docs/capturas/app-este-equipo.png` (con discos y unidades reales).


### Fix acceso rápido (18/12/2026)

- Causa: `~/.config/user-dirs.dirs` tenía `XDG_DOWNLOAD_DIR`, `XDG_DOCUMENTS_DIR` y `XDG_PICTURES_DIR` apuntando a `$HOME/` (config rota), por lo que `QStandardPaths` devolvía home para Descargas/Documentos/Imágenes.
- Fix en `MainWindow::quickLocation`: si la ruta XDG apunta al home o no existe, cae a las carpetas localizadas reales del home (`Descargas`/`Downloads`, `Documentos`/`Documents`, `Imágenes`/`Imagenes`/`Pictures`, `Música`/`Musica`/`Music`, `Vídeos`/`Videos`/`Movies`). Verificado: Descargas abre `~/Descargas` (89 elementos, symlink a `/mnt/Datos/Descargas`), Documentos/Imágenes idem. No se modificó `user-dirs.dirs` del usuario.


### Sidebar: colapsables + Pineados + marquee (18/12/2026)

- **Acceso rápido** ahora es colapsable (chevron + `settings/sidebar_quick_expanded`, default abierto). **Pineados** es una nueva sección colapsable (`settings/sidebar_pinned_expanded`) ubicada **entre Papelera y Acceso rápido**; cuando está vacía muestra una ayuda ("Clic derecho en una carpeta para anclarla acá").
- **Pineados**: se ancla una carpeta con clic derecho → **Anclar a Pineados** (ítem carpeta o carpeta actual del fondo); se persiste en `QSettings` como JSON (`settings/pinned_entries`: path, label, icon). En la sección: clic abre la carpeta; clic derecho → Abrir / Editar… (diálogo `PinEditDialog`: nombre + ícono entre 12 opciones) / Quitar de Pineados / Subir / Bajar; **arrastrar y soltar** un pineado sobre otro reordena (línea de inserción con acento, guardado al soltar). `ContextMenu::State` tiene `canPin/pinned` y acciones `PinToPinned/UnpinFromPinned`. Ícono nuevo `i-pin`.
- **Selección marquee**: arrastrar con **botón izquierdo** desde el fondo de la grilla dibuja el lazo (wash + borde de 1 px) y selecciona en vivo por intersección de rectángulos; Ctrl/Shift suma; Esc cancela; no rompe click/Ctrl/Shift/flechas/Enter/F2/drag&drop. **Botón derecho**: hace el mismo lazo en vivo pero el menú contextual del conjunto seleccionado se dispara recién al soltar (si fue click derecho sin arrastre, se comporta como click derecho normal). El reordenamiento de Pineados usa posición de inserción (arriba/abajo) con corrección al arrastrar hacia abajo.
- Pruebas offscreen: `/tmp/archivos-test/pin-tests` — 19/19 marquee + settings de pineados y 6/6 sidebar (layout, click de pin, colapsar, drag&drop reorder con corrección de índice).
- Captura: `docs/capturas/app-carpeta.png`.


### Íconos de app y dispositivos + sistema de íconos Breeze (18/12/2026)

- **Ícono de la app**: nuevo `resources/icons/app.svg` — carpeta sólida con acento naranja y sombreado (gradientes + brillo + sombra) sobre tile oscuro redondeado. Instalado en `~/.local/share/icons/hicolor/scalable/apps/org.rexx.archivos.svg` y lanzador `~/.local/share/applications/org.rexx.archivos.desktop` (copia en `resources/org.rexx.archivos.desktop`), con `kbuildsycoca6`/`update-desktop-database` corridos. Captura: `docs/capturas/app-icono.png`.
- **Íconos de dispositivos** (`resources/icons/`): `i-usb.svg` ahora es un **pendrive** (USB), `i-dvd.svg` nuevo **DVD** (medios virtuales / ISOs), `i-phone.svg` **celular** con pantalla, `i-rj45.svg` nuevo **RJ45** (reemplaza el globo en Red). `StorageTree` usa `i-usb`/`i-phone`/`i-rj45` en las tarjetas externas; `MountedUnit::iconName` permite `i-drive` (interno), `i-usb` (extraíble) y `i-dvd` (ISO montada); la grilla muestra `.iso` con el ícono Breeze de imagen ISO (`application/vnd.efi.iso`). Captura: `docs/capturas/app-este-equipo.png`.
- **Integración del subagente de íconos**: `IconProvider` (`src/iconprovider.*`, KF6::IconThemes) resuelve íconos Breeze sólidos por MIME/tipo, `.desktop`, ejecutables, carpetas especiales y miniaturas reales de fotos (cover cuadrado, caché por ruta+mtime+tamaño+px+DPR). `FolderView` dibuja con `IconProvider` (grilla y drag pixmap); sidebar usa íconos Breeze sólidos para Acceso rápido/Papelera/Este equipo; Recientes completa `iconName` por MIME. Forzado de tema `breeze-dark`/`breeze` según estilo; fallback propio de línea y carpeta sólida si no hay tema. Captura: `docs/capturas/app-carpeta.png`.
- **Pruebas**: harness offscreen `/tmp/archivos-test/pin-tests` recompilado contra main: 19/19 FolderView/marquee/pineados y 6/6 Sidebar. Smoke app `--screenshot` oscuro/claro OK (exit 0). Miniaturas y tests del subagente: 272 checks normales + 151 de fallback (harness local de la integración).

### Carpetas con miniaturas del contenido real (18/12/2026)

- **Pedido**: el usuario reportó que en el disco externo `/mnt/Juegos-prueba/carpeta-juego` (NTFS vía `fuseblk`) "no funcionan los íconos" y mostró como referencia las carpetas de Windows con documentos/fotos asomando. Diagnóstico: el sistema de íconos Breeze sí funcionaba en NTFS y en la carpeta (5 ítems, 48 subcarpetas, 103 archivos, sin imágenes); lo que faltaba era el **preview de contenido en carpetas**.
- **Implementación** (`IconProvider`): para cada carpeta local con contenido se compone un ícono propio (carpeta azul sólida con pestaña, sombreado y frente) con hasta **3 miniaturas** asomando entre la solapa y el frente:
  - fotos: miniatura real (recorte cover) usando la caché de miniaturas existente;
  - archivos: ícono Breeze real del archivo (se priorizan extensiones distintas: PDF, XLSX, PPTX, ZIP, EXE, DLL, etc.);
  - subcarpetas: mini-carpetas sólidas (si la carpeta solo tiene subcarpetas).
  - Selección: imágenes primero (hasta 3), luego archivos con extensiones variadas y por último subcarpetas; ignora ocultos, `Thumbs.db`, `desktop.ini`, `$RECYCLE.BIN` y `System Volume Information`; escanea hasta 3000 entradas por carpeta; si falla una miniatura cae al ícono Breeze de imagen; si la carpeta está vacía o no se puede leer se usa el ícono Breeze de siempre (carpeta simple o carpeta especial con emblema).
  - Carpetas especiales con contenido (Documentos, Descargas, Imágenes, Música, etc.) también muestran preview en la grilla; el sidebar mantiene sus íconos Breeze.
  - **Rendimiento/caché**: hijos elegidos en caché por ruta + mtime del directorio; preview compuesto en caché por ruta+tema+px+DPR+variante con revalidación de stats cada 2,5 s; `clearCache()` limpia todo. No depende del sistema de archivos (probado en NTFS/FUSE y ext4/btrfs).
- **Capturas**: `docs/capturas/app-carpeta.png` (demo de carpetas con previews: docs, galería de fotos, mixta, solo subcarpetas, una foto, vacía, muchas DLL).
- **Verificación**: smoke offscreen oscuro/claro en carpetas de prueba con fotos/documentos/subcarpetas, una carpeta NTFS de prueba y una carpeta grande (2025 ítems; captura completa en 3,4 s); tests propios 19/19 + 6/6. **No verificado**: hover/repintado interactivo real en KDE/Wayland sobre carpetas NTFS grandes; carpetas con >3000 entradas solo miran las primeras 3000 para elegir preview; preview de subcarpetas no es recursivo (muestra mini-carpetas).

### Preview estilo Dolphin + íconos reales de .exe + Medios virtuales (18/12/2026)

- **Íconos de ejecutables Windows**: `IconProvider` ahora usa `KIO::PreviewJob` asíncrono con los plugins `windowsexethumbnail` (extrae el ícono PE embebido de los `.exe`) y `directorythumbnail` (preview de carpetas **exactamente en el estilo de Dolphin**, 128×128 con transparencia). Se piden al poblar la grilla (`FolderView::setItems` → `IconProvider::requestPreviews`), se cachean por ruta+mtime+tamaño y repintan vía callback; mientras llegan (o si KIO falla) se muestra el fallback propio. El modo `--screenshot` espera a que terminen las previews pendientes (tope 6 s). Captura: `docs/capturas/app-carpeta.png`.
- **Medios virtuales / ISOs** (integración del subagente ISO): `IsoManager` (fuseiso `-o ro`, verificación `fuse.fuseiso` + `ro`, locks/limpieza de huérfanos, `unmountAll` al cerrar); doble clic y menú contextual sobre `.iso` (`Montar ISO (solo lectura)` / `Desmontar ISO`); sección **MEDIOS VIRTUALES** en `StorageTree` debajo de unidades externas y grupo colapsable en `Sidebar` debajo de “Este equipo” (`settings/sidebar_virtual_expanded`), con `Abrir` / `Desmontar` / `Copiar ubicación`; CLI `--mount-iso` y `--dump-isos`; tests `iso-manager-test` (108 OK, ISOs sintéticas) y `medios-virtuales-test` (57 OK) corridos contra la main. Captura: `docs/capturas/app-medios-virtuales.png`.
- **Pruebas de esta ronda**: build main OK; `medios-virtuales-test` 57/57; `iso-manager-test` 108/108; smoke offscreen en carpetas de prueba (subcarpetas, NTFS y previews). **No verificado**: interacción real con doble clic/menú ISO en KDE Wayland (sí tests sintéticos), rendimiento de KIO previews en carpetas NTFS con cientos de subcarpetas, y que el worker de thumbnail esté disponible en un sistema sin `kio-extras` (en ese caso cae al fallback propio; no hay iconos PE sin el plugin).

### Soporte de ISOs UDF puras: `archivos-udffuse` (18/12/2026)

- **Problema**: `/ruta/descargas/imagen-udf.iso` (57.553.223.680 bytes) no cargaba: `file`/7z la detectan como **UDF 1.02** (`ImplementationId: *EZB UltraISO`, VolumeId “ISO UDF de ejemplo”, partición en sector 257, sin área ISO9660 `CD001`; `fuseiso` sólo entiende ISO9660 y falla con “wrong standard identifier in volume descriptor”; Ark tampoco usa un backend UDF).
- **Solución**: nuevo ejecutable `archivos-udffuse` (`src/udffuse.cpp`, FUSE3 de alto nivel, solo lectura) con lector UDF/ECMA-167 propio y acotado:
  - Lee Anchor (sector 256), VDS, Partition Descriptor, Logical Volume Descriptor y File Set Descriptor; recorre File Entries (tag 261) y Extended File Entries (tag 266), directorios por File Identifier Descriptors (tag 257), nombres OSTA compressed unicode (8/16 bits).
  - Allocation descriptors `short_ad`/`long_ad`, extensiones tipo 3 (listas de continuación) y huecos tipo 1 (ceros); archivos grandes multi-extento (probado con `datos-1.bin` de 52,7 GB y `datos-2.bin` de 4,87 GB); permisos 0444/0555, `read` con `pread` por extento.
  - Se monta con `-o ro,subtype=archivos-udf,fsname=archivos-udf` → `/proc/self/mountinfo` muestra `fuse.archivos-udf` con `ro`; desmonta con `fusermount -u` (mismo flujo de `IsoManager`, locks, limpieza de huérfanos y `unmountAll` al cerrar).
  - `IsoManager`: detecta firmas ISO9660 (`CD001`) y UDF (`BEA01`/`NSR02`/`NSR03`); usa `archivos-udffuse` si es UDF sin ISO9660, `fuseiso` en el resto; acepta `fuse.archivos-udf` como montaje propio en verificación/desmontaje/huérfanos; `isIsoPath` acepta también UDF sin extensión `.iso`. `archivos` depende del target `archivos-udffuse` en CMake.
- **Verificación**: montaje manual del ISO con `./build/archivos-udffuse` → listado (autorun.inf 71 B, icono.ico 562.718 B, datos-1.bin 52.675.775.666 B, datos-2.bin 4.870.922.370 B, instalador.exe 5.396.157 B), `cmp` de `autorun.inf` contra el offset crudo UDF OK, cabecera `MZ` de `instalador.exe`, desmontaje limpio; app offscreen `--mount-iso` + screenshot mostrando los 5 archivos y la sección Medios virtuales, cierre desmonta todo (`--dump-isos` TOTAL: 0, sin montajes en mountinfo). Tests: `medios-virtuales-test` 57/57, `iso-manager-test` 108/108. Captura: `docs/capturas/app-medios-virtuales.png`.
- **Límites/no verificado**: UDF con VAT/UDF 2.60+ raro, particiones múltiples o nombres con casos especiales no probados; el helper sólo lee (no escritura); no probado con mouse físico el doble clic/menú sobre este ISO (sí `--mount-iso` y flujo de cierre).

### Ícono de app temático (Dolphin) + fallback PE propio para .exe en ISOs (18/12/2026)

- **Ícono de la app**: `main.cpp` ahora resuelve `QIcon::fromTheme("org.kde.dolphin")` usando el tema de íconos activo de KDE (`~/.config/kdeglobals [Icons] Theme=`, con search paths `~/.icons`, `~/.local/share/icons`, `/usr/share/icons`, `/usr/local/share/icons`), con fallbacks `system-file-manager` y `:/icons/app.svg`. El lanzador `resources/org.rexx.archivos.desktop` y `~/.local/share/applications/org.rexx.archivos.desktop` usan `Icon=org.kde.dolphin`; `update-desktop-database` + `kbuildsycoca6` corridos. Así el ícono en la barra de tareas/launcher es el mismo que KDE le da a Dolphin y cambia con el tema de íconos (antes era el SVG naranja propio fijo). Probado con prueba aparte: con `Theme=Fluent-light` resuelve `org.kde.dolphin` (no nulo, 64 px) y `does-not-exist` queda nulo. No verificado visualmente en la barra de tareas Wayland real tras el cambio de tema (Plasma resuelve el ícono del `.desktop`).
- **instalador.exe de ISO UDF de ejemplo (ISO UDF)**: el thumbnailer KIO `windowsexethumbnail` falla al leer archivos dentro de montajes FUSE (probado también con `.ico` en el montaje UDF: `KIO::PreviewJob` da `failed` aunque el archivo se lee/escribe bien con `cp`/`mmap`/`lseek` desde otros procesos). Se agregó respaldo propio en `IconProvider`: lector PE mínimo (DOS/PE/optional header, secciones, resource directory, RT_GROUP_ICON/RT_ICON incluyendo grupos con nombre como `MAINICON`, decodificación PNG o DIB 1/4/8/24/32 bpp con máscara AND) en `extractPeIcon`/`peIconPixmap`, cacheado por ruta+mtime+tamaño+px+DPR. `fileIcon` usa KIO si está listo y, si no, el lector PE para `.exe`; también aplica a íconos hijos en previews de carpetas. Ahora `instalador.exe` muestra el logo real de ISO UDF de ejemplo dentro del ISO montado; `app.ejemplo.exe`/`instalador.exe` siguen usando KIO en disco local. Captura actualizada: `docs/capturas/app-medios-virtuales.png`.
- **Pruebas**: `medios-virtuales-test` 57/57, `iso-manager-test` 108/108 tras los cambios; smoke offscreen `--mount-iso` del ISO UDF con `instalador.exe` con ícono real y cierre sin montajes. **No verificado**: iconos PE con formatos exóticos (16 bpp, RLE, grupos múltiples con selección por idioma), y el ícono temático en taskbar real de Plasma/Wayland.

### Borrado en NTFS/fuseblk + ventana de transferencias separada (18/12/2026)

- **Segundo bug de borrado en Descargas (symlink)**: además de los permisos NTFS, `selected` llegaba como `~/Descargas/...` (symlink a `/mnt/Datos/Descargas`); `resolveTargetForPath` hacía matching de texto/QStorageInfo sobre esa ruta y veía el volumen `/`, fallando con “Sin permisos de escritura en la raíz del volumen «/»”. Fix: `canonicalizeParentPath()` resuelve symlinks del directorio padre (sin resolver el último componente, para poder mover symlinks) antes de detectar volumen, hacer `rename` y validar; el `.trashinfo` conserva la ruta original para restaurar. Verificado con harness en `/mnt/Datos` vía symlink en `/tmp` y el mismo nombre largo `archivo-incompleto.pkg.part`: mover a `/mnt/Datos/.Trash-1000` OK y restaurar por la ruta del symlink OK; artefactos de prueba limpiados. Build de `archivos` recompilado.
- **Bug de borrado en Descargas**: `~/Descargas` es un symlink a `/mnt/Datos/Descargas` (NTFS `fuseblk`). `TrashManager::moveToTrash` fallaba con “«/mnt/Datos/.Trash-1000» es escribible por grupo/otros (permisos inseguros)” porque en fuseblk los bits POSIX son sintéticos (el directorio existente aparece 0775) y `ensureOwnedDir` los rechazaba. Fix: `fsEmulatesPosixModes()` (QStorageInfo: `fuseblk`, `vfat`/`fat`/`exfat`, `ntfs`/`ntfs3`, `msdos`/`umsdos`, `fuse.ntfs`/`fuse.exfat`/etc., `cifs`/`smb`) omite sólo el chequeo de bits 0022; se siguen exigiendo dueño = uid y acceso W_OK|X_OK. Reproducido y verificado con harness aislado en `/mnt/Datos` (carpeta temporal propia): `incompleto.pkg.part`, archivo vacío y archivo oculto `.oculto.parts` se movieron a `/mnt/Datos/.Trash-1000`, se restauraron y se limpió la carpeta de prueba sin tocar entradas ajenas. Tests: `medios-virtuales-test` 57/57, `iso-manager-test` 108/108.
- **Transferencias en ventana/proceso aparte**: nuevo ejecutable `archivos-transfer` (`src/transfermain.cpp`, usa `TransferEngine` + `theme`): ventana QMainWindow completa (tema claro/oscuro/acento según apariencia guardada) con título de estado, destino, barra de progreso, bytes, velocidad, ETA, archivo actual, archivos hechos/total, error/cancelado/completado, botón Cancelar (pide cancelar y queda “Cancelando…”), botón Cerrar; cerrar la ventana durante la transferencia cancela y cierra al terminar; los diálogos de conflicto de KIO se parentan a esa ventana. `MainWindow` lanza el helper con `QProcess::startDetached` en pegar (Ctrl+V/menú), soltar (drop) y cualquier copia/movimiento; `TransferEngine::resolvedClipboardUrls()` / `forgetClipboardState()` resuelven el portapapeles interno/sistema; en cortar→pegar se pasa `--clear-clipboard` y el helper limpia el portapapeles al completar. El overlay `TransferMonitor` ya no se usa para operaciones nuevas (queda sin mostrarse). `archivos` depende de `archivos-transfer` en CMake. Captura: `docs/capturas/app-transferencia-compacto.png` (estado “Copia completada”).
- **Verificación**: helper offscreen `--op copy` (archivo + carpeta, contenido correcto, exit 0) y `--op move` (mueve y borra origen, exit 0), `--screenshot` del estado final; app principal compila y arranca offscreen (`--screenshot` OK). **No verificado**: el flujo click-a-click real desde MainWindow (pegar/soltar con mouse) en KDE/Wayland, el refresco automático de la carpeta tras terminar el proceso hijo (depende de KDirWatch/activación), limpieza de portapapeles “cortar” en Wayland cuando el helper no tiene foco, y diálogos de conflicto reales de KIO.

### Ventana de transferencia estilo Windows 11 (compacta/expandible, vidrio) + menús redondeados con blur (18/12/2026)

- **`archivos-transfer` rediseñada** (`src/transfermain.cpp`): ventana frameless **solo modo compacto** (540×290) con panel `GlassPanel` redondeado (radio 16), fondo translúcido (alfa ~212 en Blur, 220 Translúcido, 236 oscuro/claro) + `KWindowEffects::enableBlurBehind(windowHandle(), true)`, brillo superior y borde; arrastre por encabezado con `QWindow::startSystemMove()` (fallback manual), botones propios de minimizar y cerrar; cerrar durante transferencia cancela y cierra al terminar.
  - Contenido compacto: título con tipo y cantidad (“Copiando/Moviendo N elementos”; al terminar “Copia/Movimiento completado”), líneas “De: …” y “A: …” (elididas al medio con tooltip; origen = ruta completa si es 1 fuente, carpeta común si son varias del mismo directorio, o “N elementos”), `SpeedGraph` (64 px), fila `% · velocidad · faltan mm:ss`, **archivos restantes** (`Quedan N archivos` / `Queda 1 archivo`), **archivo actual** (elidido al medio con tooltip) y botón Cancelar/Cerrar (acento al completar). Se quitó el modo expandible y el botón de detalles.
  - **Gráfico estilo Windows 11** (`SpeedGraph`): barra redondeada con relleno de progreso, barra fina inferior, área/curva de velocidad muestreada (hasta 90 muestras suavizadas, crece de izquierda a derecha durante la copia y se estira al completar), shimmer animado cuando KIO aún no informa total, colores de acento/error según estado. Todos los colores se componen con `over(fg, bg)` para respetar los alfas de la paleta Blur/Translúcido. Captura: `docs/capturas/app-transferencia-compacto.png`.
- **Menús contextuales** (`src/roundedmenu.h/.cpp`, `RoundedMenu : QMenu`): reemplazan a `QMenu` en `ContextMenu::buildMenu`, menús de particiones/ocultas/Medios virtuales/Abrir con… de `MainWindow` y menú de Pineados del `Sidebar`. `WA_TranslucentBackground` + `Qt::FramelessWindowHint | NoDropShadowWindowHint`, QSS transparente para ítems (padding automático con/sin íconos, selección `rgba(accent,66)` con borde acento translúcido, separadores con línea compuesta), `paintEvent` dibuja el panel redondeado (radio 12) con `CompositionMode_DestinationOver` (fondo alfa 205 Blur / 214 Translúcido / 228 oscuro-claro + brillo + borde) y `KWindowEffects::enableBlurBehind` al mostrarse/redimensionarse. Captura offscreen compuesta: `docs/capturas/app-menu-contextual.png`. `ContextMenu::applyMenuStyle` conserva compatibilidad para `QMenu` planos.
- **Verificación**: `archivos` y `archivos-transfer` compilan; helper offscreen copia y mueve con `--screenshot` compacto/expandido (exit 0), `medios-virtuales-test` 57/57. **No verificado**: blur real KWin en Wayland/X11 sobre ventana frameless y menús (offscreen no hay compositor), arrastre real y minimizar/restaurar en KDE, gráfico con una transferencia larga real (se probó con copias rápidas de 1 muestra; la lógica de muestras múltiples no se ejercitó con archivos grandes), navegación por teclado/submenús de `RoundedMenu` en escritorio real.

### Eliminación con ventana de progreso (18/12/2026)

- Antes: `FileAction::Delete` (permanente) borraba con `QDir::removeRecursively()`/`QFile::remove()` en el hilo GUI y `MoveToTrash` llamaba a `TrashManager::moveToTrash` sincrónico; con miles de archivos la app se congelaba. Ahora `MainWindow` lanza `archivos-transfer --op delete` o `--op trash` en otro proceso (`spawnDeleteOp`); si el helper no existe cae al camino sincrónico anterior.
- `archivos-transfer`: `DeleteEngine` (hilo propio) para `--op delete`: fase de conteo (indeterminada, “Calculando…” + archivo actual) y fase de borrado recursivo POSIX (no sigue symlinks) con progreso por bytes/archivos, velocidad, ETA, restantes y archivo actual; cancelar detiene el borrado (pueden quedar parciales); errores se muestran en la línea de estado (se agregó `m_errorText`). `--op trash`: ejecuta `TrashManager::moveToTrash` (con overload nuevo con callback de progreso) en el hilo; muestra “Moviendo a la papelera”, restantes y archivo actual; en la ventana se oculta la línea “A:” para estas operaciones. `TransferInfo::Type` suma `Delete` y `Trash` (títulos en helper/monitor).
- **Fix extra en TrashManager**: `effectiveVolumeRoots()` ya no agrega `/` como volumen externo (cuando `/home` es un montaje aparte intentaba crear `/.Trash-$uid` y fallaba con “Sin permisos de escritura en la raíz del volumen «/»”); los archivos del FS raíz van a la papelera del home o a la de su montaje real vía QStorageInfo. También se agregó `moveToTrash(paths, errors, progress)`.
- **Verificado**: helper `--op delete` con carpeta de 52 archivos/subcarpetas → borrada, exit 0, captura `docs/capturas/app-transferencia-eliminar.png`; `--op trash` con `XDG_DATA_HOME` aislado → archivo movido a `Trash/files` + `.trashinfo`, exit 0; app compila y arranca; `medios-virtuales-test` 57/57. **No verificado**: cancelar a mitad de un borrado enorme, miles de archivos reales en NTFS, y las acciones “Vaciar papelera” / “Eliminar definitivamente” dentro de la página Papelera (`TrashView`) siguen siendo sincrónicas en el proceso principal.

### Integración completa como gestor de archivos por defecto de KDE (18/12/2026)

- **Auditoría** (`tests/kde_default_audit.sh`): 54 checks, 0 fallos. Verifica:
  1. `desktop-file-validate` sin errores ni warnings; claves equivalentes a Dolphin (`Type`, `Icon=org.kde.dolphin`, `Exec` con `%U` y binario, `MimeType=inode/directory;`, `Terminal=false`, `Categories` con FileManager/FileTools, `InitialPreference`, `StartupNotify`, `StartupWMClass`, `GenericName`, `Keywords`, `X-KDE-Shortcuts=Meta+E`).
  2. Instalación de usuario: `.desktop` idéntico al repo, `.service` D-Bus y override systemd.
  3. Default MIME: `xdg-mime query default inode/directory` = `org.rexx.archivos.desktop`, `gio mime inode/directory` lo marca predeterminado y registrado.
  4. CLI/URLs offscreen: carpeta local, `file://`, `--select a b`, `trash:/`, múltiples argumentos `%U`.
  5. `xdg-open` en entorno KDE aislado lanza `archivos <carpeta>`.
  6. D-Bus en bus aislado (`dbus-run-session`): el daemon toma `org.freedesktop.FileManager1`, introspección con firmas exactas (`ShowFolders(as,s)`, `ShowItems(as,s)`, `ShowItemProperties(as,s)`, `SortOrderForUrl(s)->(s,s)`), llamadas OK, `SortOrderForUrl` devuelve `('name','ascending'|'descending')`, sigue vivo.
  7. Activación D-Bus con `.service` de usuario: activa `archivos --daemon` (no Dolphin).
- **Código nuevo**: `src/filemanager1.h/.cpp` (QDBus, `Q_SCRIPTABLE`), `FolderView::selectPaths()`, `MainWindow::openUris(args, select)` / `showPropertiesForUris()` / `applyPendingSelection()` (selección tras listado KIO asíncrono), `main.cpp`: opciones `--daemon` y `--select`, ventana perezosa en modo daemon, registro del servicio D-Bus (si el nombre ya está tomado no es fatal), orden de sort desde `appsettings`; manejo de `trash:/` y `recentlyused:/`, URLs remotas y múltiples posicionales; `Qt6::DBus` en CMake.
- **Instalado en el sistema del usuario**:
  - `~/.config/mimeapps.list`: `inode/directory=org.rexx.archivos.desktop` (backup previo en `/tmp/archivos-test/mimeapps.list.pre-archivos.bak`; se conservaron las demás asociaciones).
  - `~/.local/share/applications/org.rexx.archivos.desktop` actualizado; `update-desktop-database` y `kbuildsycoca6` corridos.
  - `~/.local/share/dbus-1/services/org.freedesktop.FileManager1.service` → `archivos --daemon`.
  - `~/.config/systemd/user/plasma-dolphin.service` (override; copia en `resources/plasma-dolphin.service`) para que dbus-broker (que cachea el `.service` de sistema de Dolphin con `SystemdService=plasma-dolphin.service`) lance Archivos; `systemctl --user daemon-reload` corrido.
  - **Verificación real sin abrir ventana**: llamada a `SortOrderForUrl` en la sesión real activó `plasma-dolphin.service` → PID con cmdline `~/Proyectos/archivos/build/archivos --daemon`, respondió `('name','ascending')`; luego `systemctl --user stop plasma-dolphin.service`. No quedaron daemons.
- **Otros tests**: `medios-virtuales-test` 57/57; harness de grilla/sidebar 19/19 y 6/6.
- **Para revertir**: `xdg-mime default org.kde.dolphin.desktop inode/directory`; borrar `~/.local/share/dbus-1/services/org.freedesktop.FileManager1.service` y `~/.config/systemd/user/plasma-dolphin.service`; `systemctl --user daemon-reload`.
- **No verificado**: click real “Mostrar en carpeta” desde un navegador/portal KDE (sí D-Bus real + activación), abrir carpeta con doble clic desde el escritorio real (sí `xdg-open` aislado), y `SortOrderForUrl` devuelve `modified` para orden por fecha (rol que KDE espera puede variar).