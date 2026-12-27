cmake_minimum_required(VERSION 3.20)
project(archivos VERSION 1.1.5 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Svg Concurrent DBus)
find_package(KF6CoreAddons REQUIRED)
find_package(KF6Config REQUIRED)
find_package(KF6Solid REQUIRED)
find_package(KF6KIO REQUIRED)
find_package(KF6WindowSystem REQUIRED)
find_package(KF6Notifications REQUIRED)
find_package(KF6IconThemes REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FUSE3 REQUIRED IMPORTED_TARGET fuse3)

qt_add_executable(archivos
    src/main.cpp
    src/filemanager1.cpp
    src/filemanager1.h
    src/theme.cpp
    src/appsettings.cpp
    src/devices.cpp
    src/sidebar.cpp
    src/storagetree.cpp
    src/dockbar.cpp
    src/optionspanel.cpp
    src/roundedmenu.cpp
    src/pinnededitdialog.cpp
    src/fstabmountdialog.cpp
    src/formatdialog.cpp
    src/folderview.cpp
    src/iconprovider.cpp
    src/mountmanager.cpp
    src/isomanager.cpp
    src/mainwindow.cpp
    src/contextmenu.cpp
    src/propertiesdialog.cpp
    src/batchmanager.cpp
    src/batchrenamedialog.cpp
    src/transferengine.cpp
    src/transfermonitor.cpp
    src/trashview.cpp
    src/trashmanager.cpp
    resources/actions.qrc
    resources/resources.qrc
)

target_link_libraries(archivos PRIVATE
    Qt6::Widgets
    Qt6::DBus
    Qt6::Svg
    KF6::CoreAddons
    KF6::ConfigCore
    KF6::Solid
    KF6::KIOCore
    KF6::KIOWidgets
    KF6::KIOGui
    KF6::WindowSystem
    KF6::Notifications
    KF6::IconThemes
    Qt6::Concurrent
)

# Prueba CLI de IsoManager (montaje/desmontaje real con fuseiso).
# Target opcional de staging: no hace falta integrarlo en el proyecto principal.
add_executable(iso-manager-test
    tests/isomanager_test.cpp
    src/isomanager.cpp
)
target_include_directories(iso-manager-test PRIVATE src)
target_link_libraries(iso-manager-test PRIVATE Qt6::Core)

# Prueba offscreen de integración de "Medios virtuales" (StorageTree + Sidebar + MainWindow).
# Target opcional de staging: compila las fuentes de la app sin main.cpp.
add_executable(medios-virtuales-test
    tests/medios_virtuales_test.cpp
    src/theme.cpp
    src/appsettings.cpp
    src/devices.cpp
    src/sidebar.cpp
    src/storagetree.cpp
    src/dockbar.cpp
    src/optionspanel.cpp
    src/pinnededitdialog.cpp
    src/fstabmountdialog.cpp
    src/formatdialog.cpp
    src/roundedmenu.cpp
    src/folderview.cpp
    src/iconprovider.cpp
    src/mountmanager.cpp
    src/isomanager.cpp
    src/mainwindow.cpp
    src/contextmenu.cpp
    src/propertiesdialog.cpp
    src/batchmanager.cpp
    src/batchrenamedialog.cpp
    src/transferengine.cpp
    src/transfermonitor.cpp
    src/trashview.cpp
    src/trashmanager.cpp
    resources/actions.qrc
    resources/resources.qrc
)
target_include_directories(medios-virtuales-test PRIVATE src)
target_link_libraries(medios-virtuales-test PRIVATE
    Qt6::Widgets
    Qt6::Svg
    KF6::CoreAddons
    KF6::ConfigCore
    KF6::Solid
    KF6::KIOCore
    KF6::KIOWidgets
    KF6::KIOGui
    KF6::WindowSystem
    KF6::Notifications
    KF6::IconThemes
    Qt6::Concurrent
)

# Prueba offscreen del diálogo de auto-montaje (edición de fstab con archivo temporal).
add_executable(fstab-dialog-test
    tests/fstab_dialog_test.cpp
    src/fstabmountdialog.cpp
    src/formatdialog.cpp
    src/theme.cpp
)
target_include_directories(fstab-dialog-test PRIVATE src)
target_link_libraries(fstab-dialog-test PRIVATE
    Qt6::Widgets
    Qt6::Svg
    KF6::CoreAddons
    KF6::ConfigCore
)

# Servidor FUSE3 propio de solo lectura para imágenes UDF (ECMA-167) sin
# área ISO9660, que fuseiso no puede montar. Se invoca desde IsoManager.
add_executable(archivos-udffuse src/udffuse.cpp)
target_link_libraries(archivos-udffuse PRIVATE PkgConfig::FUSE3)

add_dependencies(archivos archivos-udffuse)
if(TARGET iso-manager-test)
    add_dependencies(iso-manager-test archivos-udffuse)
endif()
if(TARGET medios-virtuales-test)
    add_dependencies(medios-virtuales-test archivos-udffuse)
endif()

# Ventana/proceso independiente para transferencias KIO (copiar/mover).
add_executable(archivos-transfer
    src/transfermain.cpp
    src/transferengine.cpp
    src/transferengine.h
    src/trashmanager.cpp
    src/trashmanager.h
    src/theme.cpp
    src/theme.h
    src/roundedmenu.cpp
    src/roundedmenu.h
    resources/resources.qrc
)
target_include_directories(archivos-transfer PRIVATE src)
target_link_libraries(archivos-transfer PRIVATE
    Qt6::Widgets
    Qt6::Svg
    KF6::CoreAddons
    KF6::ConfigCore
    KF6::KIOCore
    KF6::KIOWidgets
    KF6::KIOGui
    KF6::WindowSystem
)
add_dependencies(archivos archivos-transfer)
