# Archivos v1.1.5 — formateo rápido de particiones

## Nuevo

- Menú contextual de partición → **Formatear partición…**
- Sistemas: **ext4**, **btrfs**, **FAT32**, **exFAT**, **NTFS** (rápido con `-f`).
- Detecta herramienta faltante (`mkfs.*`) y ofrece instalar el paquete (e2fsprogs/btrfs-progs/dosfstools/exfatprogs/ntfsprogs).
- Confirmación destructiva, desmonta antes de formatear, ejecuta con `sudo -n`/`pkexec`.

Base para el administrador de particiones completo.
