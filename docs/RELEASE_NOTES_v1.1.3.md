# Archivos v1.1.3 — NTFS-3G: detección de dependencia e instalación

## Fix

- Si se selecciona `ntfs-3g` y el paquete no está instalado, el diálogo lo detecta y muestra aviso + botón **Instalar ntfs-3g…** (usa `pkexec`/`sudo -n`; soporta pacman/apt/dnf/zypper).
- Evita el error de montaje “tipo de sistema de ficheros ntfs-3g desconocido” guiando al usuario a instalar la dependencia o usar `ntfs3` (kernel).
