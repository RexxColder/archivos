# Mockup — explorador de archivos

Prototipo visual navegable en HTML/CSS/JS puro (sin stack definido). Abrir `index.html` en Chromium/Chrome (ventana 1366×900).

## Estética
Tomada del fork de WinRust (`plugins/rust-explorer`, rama `fork` v0.5.16):
- Tema oscuro normal: fondo `#161618`, líneas `#2e2e32`, hover `#242428`, activo `#2c2c31`, acento azul `#0a84ff`, texto `#f5f5f7`, secundario `#8e8e93`. Plano, sin gradientes/glow/sombras.
- Tema claro: estilo "Road" (ivory `#f7f5f0`, línea `#e2dccf`, acento oro `#b08634`).
- Sidebar 232 px con secciones uppercase + hairline, fila activa con barra azul de 3 px, tags azules para montajes, barras de uso azules.

## Qué se puede probar
- **Árbol principal "Este Equipo"**: discos internos (nvme0n1, sda, sdb, sdc) con modelo/capacidad → particiones con etiqueta, fs, tamaño y tag azul del punto de montaje.
- **Unidades externas**: grupos separados por tipo (USB, MTP, Red) debajo del árbol interno.
- **Sidebar**: Acceso rápido (click navega), resumen de capacidad y switch de tema claro/oscuro.
- **Click en un montaje** (ej. `/mnt/Datos`): abre la vista de carpeta con grilla de iconos (48 px, íconos planos).
- **Dock inferior**: atrás/adelante/subir, ruta, búsqueda (filtra en la grilla), toggle árbol/grilla.
- **Papelera**: estado vacío.

## Datos
Los discos/particiones/montajes son los reales de esta máquina (lsblk). El contenido de las carpetas y los tamaños de archivo son de demo.

## Capturas
- `vista-este-equipo.png`
- `vista-carpeta.png`
- `vista-este-equipo-claro.png`
