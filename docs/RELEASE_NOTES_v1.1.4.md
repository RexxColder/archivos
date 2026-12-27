# Archivos v1.1.4 — acciones NTFS en menú contextual

## Nuevo

En el menú contextual de particiones NTFS:
- **NTFS: reparar (ntfsfix)**: ejecuta `ntfsfix` (pide desmontar antes). Si falta, ofrece instalar `ntfsprogs`/`ntfs-3g`.
- **NTFS: quitar hibernación de Windows…**: monta con `ntfs-3g -o remove_hiberfile` para limpiar el archivo de hibernación (con confirmación de riesgo). Útil cuando NTFS queda en solo lectura por Inicio rápido/hibernación de Windows.

Ambas acciones usan `sudo -n`/`pkexec`.
