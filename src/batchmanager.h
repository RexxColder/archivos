#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

// Resultado de renombrar UN archivo dentro de un plan de renombrado en lote.
struct BatchRenameItem {
    QString oldPath;   // ruta absoluta original
    QString oldName;   // nombre original (sin carpeta)
    QString newName;   // nombre destino calculado (sin carpeta)
    QString newPath;   // ruta absoluta destino
    QString error;     // motivo si este ítem no se puede renombrar
    bool hasError = false;
    bool unchanged = false; // newName == oldName
};

// Plan completo de renombrado: previsualización + validación.
struct BatchPlan {
    QVector<BatchRenameItem> items;
    QStringList errors; // errores globales o por ítem, en texto legible
    QString pattern;
    int startIndex = 1;

    // Un plan vacío (sin ítems) no es válido para aplicar.
    bool isValid() const { return errors.isEmpty() && !items.isEmpty(); }
    bool hasChanges() const;
};

// Resultado de aplicar un plan.
struct BatchResult {
    bool ok = false;             // true si TODOS los renombres se aplicaron (o eran no-op)
    bool applied = false;        // true si se renombró al menos un archivo
    int renamedCount = 0;        // cantidad de archivos efectivamente renombrados
    bool rolledBack = false;     // true si hubo fallo y se restauró todo lo ya renombrado
    QString error;               // error principal (legible)
    QStringList rollbackErrors;  // errores al intentar restaurar (si los hubo)
    QStringList newPaths;        // rutas finales, en el mismo orden que el plan (si ok)
};

// Lógica pura de renombrado en lote (sin UI, testeable headless).
//
// Reglas del patrón (estilo Dolphin):
//  - Cada grupo de '#' se reemplaza por la numeración consecutiva desde startIndex.
//    Un '#' => "1", "2", ...; "##" => "01", "02", ... (relleno con ceros del ancho del grupo).
//  - Si el patrón NO tiene extensión (no hay un '.' con sufijo después), se conserva la
//    extensión original de cada archivo (completa: "tar.gz" incluido).
//  - Si el patrón SÍ tiene extensión, se usa la del patrón (ej. "Foto #.jpg").
//  - No se permite '/' ni nombres vacíos, "." o ".."; largo máximo 255 bytes.
//  - Colisiones: dos destinos iguales, o un destino que ya existe y no es el mismo archivo
//    origen (incluye destinos que son origen de otro ítem del lote) => error, no se renombra nada.
//  - Un ítem cuyo destino es igual a su origen queda "unchanged" y no se renombra.
class BatchRenamer
{
public:
    // Firma de la función de renombrado. Por defecto QFile::rename; inyectable en tests
    // para forzar fallos a mitad de camino y verificar el rollback.
    using RenameFn = std::function<bool(const QString &from, const QString &to)>;

    // Calcula el nombre destino para UN archivo (sin validar existencia ni colisiones).
    static QString previewName(const QString &pattern, const QString &originalName, int number);

    // Construye y valida el plan para todas las rutas (en el orden dado).
    static BatchPlan plan(const QStringList &paths, const QString &pattern, int startIndex = 1);

    // Aplica el plan. Si un renombre falla, revierte (rollback) los anteriores en orden inverso.
    static BatchResult apply(const BatchPlan &plan, const RenameFn &renameFn = {});
};
