# Archivos v1.1.2 — NTFS: ntfs3/ntfs-3g y tuning manual de fstab

## Cambios

- **NTFS**: el diálogo de auto-montaje detecta `ntfs` (blkid) y sugiere `ntfs3` (driver kernel, recomendado). Se agregó `ntfs-3g` como opción de compatibilidad (FUSE, requiere paquete `ntfs-3g`).
- **Presets NTFS**: al elegir `ntfs3` o `ntfs-3g` se sugieren opciones base (`uid/gid/dmask/fmask`, y `big_writes` para ntfs-3g) sin pisar una entrada existente.
- **Línea fstab editable**: la línea se puede tunear manualmente (campo editable + botón ↺ para regenerar desde los campos); al guardar se usa la línea/valores tuneados.
- Fix incluido de v1.1.1 (la opción «Agregar auto montaje…» aparecía solo con nombre corto de dispositivo).

## Notas NTFS (Linux)

- `ntfs3`: driver del kernel (Paragon, Linux 5.15+). Rápido y recomendado.
- `ntfs-3g`: FUSE, máxima compatibilidad; más lento; necesita `ntfs-3g` instalado.
- Si Windows dejó el volumen en hibernación/fast startup, ntfs3 puede rechazar el montaje: desactivar inicio rápido en Windows o usar `remove_hiberfile` (con cuidado) / `force` según el caso.
