# Archivos v1.1.1 — fix menú auto-montaje

## Fix

- **«Agregar auto montaje…» no aparecía en el menú contextual** de particiones no montadas: la acción se mostraba solo si el dispositivo empezaba con `/dev/`, pero la vista pasa el nombre corto (`sda1`, `nvme0n1p2`). Se normaliza a ruta completa (`/dev/...`) y la opción aparece correctamente.

Incluye todo lo de v1.1.0 (icono propio, ventana de transferencias rediseñada, diálogo de auto-montaje en `/etc/fstab`).

## Instalación

```bash
curl -fsSL https://github.com/RexxColder/archivos/releases/download/v1.1.1/install.sh -o install.sh
chmod +x install.sh
./install.sh
```
