#include "batchmanager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>

namespace {

// Devuelve la plantilla completa (patrón + extensión original si el patrón no trae una).
QString buildTemplate(const QString &pattern, const QString &originalName)
{
    // ¿El patrón tiene extensión? Último '.' que no sea el primero ni el último carácter
    // y cuyo sufijo no contenga espacios ni separadores.
    bool patternHasExt = false;
    int dot = -1;
    for (int i = pattern.size() - 1; i > 0; --i) {
        if (pattern.at(i) == QLatin1Char('.')) {
            dot = i;
            break;
        }
        if (pattern.at(i) == QLatin1Char('/'))
            break;
    }
    if (dot > 0 && dot < pattern.size() - 1) {
        const QString suffix = pattern.mid(dot + 1);
        if (!suffix.contains(QLatin1Char(' ')) && !suffix.contains(QLatin1Char('\t'))
            && !suffix.contains(QLatin1Char('/'))) {
            patternHasExt = true;
        }
    }
    if (patternHasExt)
        return pattern;

    const QString origSuffix = QFileInfo(originalName).completeSuffix();
    if (origSuffix.isEmpty())
        return pattern;
    QString base = pattern;
    if (!base.endsWith(QLatin1Char('.')))
        base += QLatin1Char('.');
    base += origSuffix;
    return base;
}

QString expandNumber(const QString &tmpl, int number)
{
    QString out;
    out.reserve(tmpl.size() + 8);
    for (int i = 0; i < tmpl.size();) {
        if (tmpl.at(i) != QLatin1Char('#')) {
            out.append(tmpl.at(i));
            ++i;
            continue;
        }
        int run = 0;
        while (i + run < tmpl.size() && tmpl.at(i + run) == QLatin1Char('#'))
            ++run;
        const QString digits = QString::number(number);
        if (run > 1)
            out.append(digits.rightJustified(run, QLatin1Char('0')));
        else
            out.append(digits);
        i += run;
    }
    return out;
}

QString validatePattern(const QString &pattern)
{
    if (pattern.trimmed().isEmpty())
        return QStringLiteral("El patrón no puede estar vacío.");
    if (pattern.contains(QLatin1Char('/')) || pattern.contains(QLatin1Char('\\')))
        return QStringLiteral("El patrón no puede contener separadores de carpeta ('/' o '\\').");
    if (pattern.contains(QChar(0)))
        return QStringLiteral("El patrón contiene caracteres inválidos.");
    return QString();
}

QString validateResultName(const QString &name)
{
    if (name.isEmpty())
        return QStringLiteral("El nombre resultante está vacío.");
    if (name == QLatin1String(".") || name == QLatin1String(".."))
        return QStringLiteral("El nombre resultante no puede ser '.' ni '..'.");
    if (name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) || name.contains(QChar(0)))
        return QStringLiteral("El nombre resultante contiene caracteres inválidos.");
    if (QFile::encodeName(name).size() > 255)
        return QStringLiteral("El nombre resultante supera los 255 bytes permitidos.");
    return QString();
}

} // namespace

bool BatchPlan::hasChanges() const
{
    for (const BatchRenameItem &it : items) {
        if (!it.hasError && !it.unchanged)
            return true;
    }
    return false;
}

QString BatchRenamer::previewName(const QString &pattern, const QString &originalName, int number)
{
    if (pattern.isEmpty())
        return QString();
    return expandNumber(buildTemplate(pattern, originalName), number);
}

BatchPlan BatchRenamer::plan(const QStringList &paths, const QString &pattern, int startIndex)
{
    BatchPlan result;
    result.pattern = pattern;
    result.startIndex = startIndex;

    if (paths.isEmpty()) {
        result.errors.append(QStringLiteral("No hay archivos seleccionados para renombrar."));
        return result;
    }

    const QString patternError = validatePattern(pattern);
    const bool patternOk = patternError.isEmpty();
    if (!patternOk)
        result.errors.append(patternError);

    result.items.reserve(paths.size());
    QHash<QString, QVector<int>> destinations; // newPath -> índices de ítems

    for (int i = 0; i < paths.size(); ++i) {
        const QFileInfo fi(QDir::cleanPath(paths.at(i)));
        BatchRenameItem item;
        item.oldPath = fi.absoluteFilePath();
        item.oldName = fi.fileName();
        if (item.oldName.isEmpty()) {
            item.oldName = paths.at(i);
            item.oldPath = QDir::cleanPath(paths.at(i));
        }

        if (patternOk) {
            item.newName = previewName(pattern, item.oldName, startIndex + i);
            item.newPath = fi.absolutePath() + QLatin1Char('/') + item.newName;
            const QString nameError = validateResultName(item.newName);
            if (!nameError.isEmpty()) {
                item.hasError = true;
                item.error = nameError;
            }
            item.unchanged = !item.hasError && item.newPath == item.oldPath;
        }

        if (!fi.exists() && !fi.isSymLink()) {
            item.hasError = true;
            item.error = QStringLiteral("El archivo ya no existe.");
        }

        if (patternOk && !item.hasError)
            destinations[item.newPath].append(i);

        result.items.append(item);
    }

    // Colisiones entre resultados del mismo lote.
    for (auto it = destinations.cbegin(); it != destinations.cend(); ++it) {
        if (it.value().size() < 2)
            continue;
        const QString name = QFileInfo(it.key()).fileName();
        for (int idx : it.value()) {
            BatchRenameItem &item = result.items[idx];
            if (!item.hasError) {
                item.hasError = true;
                item.error = QStringLiteral("Dos archivos quedarían con el mismo nombre «%1».").arg(name);
            }
        }
    }

    // Colisiones con archivos existentes en disco (que no sean el propio origen).
    if (patternOk) {
        for (int i = 0; i < result.items.size(); ++i) {
            BatchRenameItem &item = result.items[i];
            if (item.hasError || item.unchanged)
                continue;
            const QFileInfo target(item.newPath);
            if (target.exists() || target.isSymLink()) {
                item.hasError = true;
                item.error = QStringLiteral("Ya existe un archivo o carpeta llamado «%1».").arg(item.newName);
            }
        }
    }

    // Errores legibles por ítem.
    for (const BatchRenameItem &item : result.items) {
        if (!item.hasError)
            continue;
        const QString label = item.oldName.isEmpty() ? item.oldPath : item.oldName;
        const QString line = QStringLiteral("%1: %2").arg(label, item.error);
        if (!result.errors.contains(line))
            result.errors.append(line);
    }

    return result;
}

BatchResult BatchRenamer::apply(const BatchPlan &plan, const RenameFn &renameFn)
{
    BatchResult res;
    if (!plan.isValid()) {
        res.error = plan.errors.isEmpty() ? QStringLiteral("El plan de renombrado no es válido.")
                                          : plan.errors.join(QLatin1Char('\n'));
        return res;
    }

    // Revalidación justo antes de tocar el disco (el estado pudo cambiar desde la vista previa).
    QSet<QString> targets;
    for (const BatchRenameItem &it : plan.items) {
        if (it.hasError) {
            res.error = it.error.isEmpty() ? QStringLiteral("El plan contiene errores.") : it.error;
            return res;
        }
        if (it.unchanged)
            continue;
        if (targets.contains(it.newPath)) {
            res.error = QStringLiteral("Dos archivos quedarían con el mismo nombre «%1».").arg(it.newName);
            return res;
        }
        targets.insert(it.newPath);
        const QFileInfo target(it.newPath);
        if (target.exists() || target.isSymLink()) {
            res.error = QStringLiteral("Ya existe un archivo o carpeta llamado «%1».").arg(it.newName);
            return res;
        }
        const QFileInfo source(it.oldPath);
        if (!source.exists() && !source.isSymLink()) {
            res.error = QStringLiteral("El archivo «%1» ya no existe.").arg(it.oldName);
            return res;
        }
    }

    const RenameFn doRename = renameFn
        ? renameFn
        : RenameFn([](const QString &from, const QString &to) { return QFile::rename(from, to); });

    QVector<QPair<QString, QString>> done; // (from, to) ya renombrados
    done.reserve(plan.items.size());

    auto rollback = [&]() {
        bool allOk = true;
        for (int i = done.size() - 1; i >= 0; --i) {
            const QString &from = done.at(i).first;
            const QString &to = done.at(i).second;
            bool restored = false;
            if (renameFn)
                restored = doRename(to, from);
            else
                restored = QFile::rename(to, from);
            if (!restored) {
                allOk = false;
                res.rollbackErrors.append(
                    QStringLiteral("No se pudo restaurar «%1» → «%2».").arg(to, from));
            }
        }
        res.rolledBack = allOk;
        res.newPaths.clear();
        res.renamedCount = 0;
        res.applied = false;
    };

    for (const BatchRenameItem &it : plan.items) {
        if (it.unchanged) {
            res.newPaths.append(it.oldPath);
            continue;
        }

        // Chequeo extra por si algo apareció entre la revalidación y este ítem.
        const QFileInfo targetNow(it.newPath);
        bool ok = false;
        if (targetNow.exists() || targetNow.isSymLink()) {
            ok = false;
        } else if (renameFn) {
            ok = doRename(it.oldPath, it.newPath);
        } else {
            ok = QFile::rename(it.oldPath, it.newPath);
        }

        if (!ok) {
            res.error = QStringLiteral("No se pudo renombrar «%1» a «%2».").arg(it.oldName, it.newName);
            if (done.isEmpty()) {
                res.rolledBack = false;
                res.newPaths.clear();
                res.renamedCount = 0;
                res.applied = false;
            } else {
                rollback();
            }
            return res;
        }

        done.append({it.oldPath, it.newPath});
        res.newPaths.append(it.newPath);
        ++res.renamedCount;
    }

    res.ok = true;
    res.applied = res.renamedCount > 0;
    return res;
}
