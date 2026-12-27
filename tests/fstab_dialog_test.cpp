#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTextStream>

#include <cstdlib>

#include "fstabmountdialog.h"
#include "theme.h"

namespace {

int g_pass = 0;
int g_fail = 0;

QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

void check(bool cond, const QString &label)
{
    if (cond) {
        ++g_pass;
        out() << "  [OK]   " << label << "\n";
    } else {
        ++g_fail;
        out() << "  [FAIL] " << label << "\n";
    }
    out().flush();
}

QString readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("archivos-fstab-test"));
    theme::loadSettings();

    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        out() << "No se pudo crear directorio temporal\n";
        return 1;
    }
    const QString fstab = tmp.filePath(QStringLiteral("fstab"));
    qputenv("ARCHIVOS_FSTAB", fstab.toUtf8());

    out() << "\n== Formato de línea fstab ==\n";
    FstabEntry e;
    e.source = QStringLiteral("UUID=abcd-1234");
    e.mountPoint = QStringLiteral("/mnt/datos");
    e.fsType = QStringLiteral("ext4");
    e.options = QStringLiteral("defaults,nofail");
    check(formatFstabLine(e) == QStringLiteral("UUID=abcd-1234  /mnt/datos  ext4  defaults,nofail  0 0"),
          "línea con doble espacio y dump/pass");

    out() << "\n== Diálogo: sugerencias y alta ==\n";
    QFile(fstab).remove();
    FstabMountDialog dlg(QStringLiteral("/dev/null"), QStringLiteral("Datos"), nullptr);
    const FstabEntry initial = dlg.entry();
    check(initial.mountPoint.startsWith(QStringLiteral("/mnt/")), "sugiere /mnt/...");
    check(initial.options == QStringLiteral("defaults,nofail"), "opciones por defecto");
    check(initial.fsType == QStringLiteral("auto"), "fsType auto si no se detecta");
    const auto *preview = dlg.findChild<QLineEdit *>(QStringLiteral("fstabPreview"));
    check(preview != nullptr && preview->text().contains(QStringLiteral("/mnt/")),
          "preview editable muestra la línea");

    // NTFS: debe ofrecer ntfs3 y ntfs-3g.
    const auto combos = dlg.findChildren<QComboBox *>();
    bool hasNtfs3 = false, hasNtfs3g = false;
    for (auto *cb : combos) {
        if (cb->findText(QStringLiteral("ntfs3")) >= 0) hasNtfs3 = true;
        if (cb->findText(QStringLiteral("ntfs-3g")) >= 0) hasNtfs3g = true;
    }
    check(hasNtfs3 && hasNtfs3g, "lista de FS incluye ntfs3 y ntfs-3g");

    QString err, warn;
    check(FstabMountDialog::applyEntry(initial, false, &err, &warn), "applyEntry alta sin error: " + err);
    const QString afterAdd = readFile(fstab);
    check(afterAdd.contains(formatFstabLine(initial)), "línea agregada al fstab");

    out() << "\n== Diálogo: edición de entrada existente ==\n";
    const QString manual = QStringLiteral("# comment\nUUID=dead-beef  /mnt/viejo  ntfs3  defaults,nofail  0 0\n");
    QFile f2(fstab);
    if (!f2.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return 1;
    f2.write(manual.toUtf8());
    f2.close();

    FstabMountDialog edit(QStringLiteral("/dev/sdz1"), QStringLiteral("Viejo"), nullptr);
    const FstabEntry prefilled = edit.entry();
    check(prefilled.source == QStringLiteral("UUID=dead-beef"), "precarga source desde fstab");
    check(prefilled.mountPoint == QStringLiteral("/mnt/viejo"), "precarga punto de montaje");
    check(prefilled.fsType == QStringLiteral("ntfs3"), "precarga tipo FS");
    check(prefilled.options == QStringLiteral("defaults,nofail"), "precarga opciones");
    check(prefilled.originalLine == QStringLiteral("UUID=dead-beef  /mnt/viejo  ntfs3  defaults,nofail  0 0"),
          "guarda línea original para reemplazarla");

    FstabEntry updated = prefilled;
    updated.options = QStringLiteral("defaults,nofail,uid=1000");
    updated.originalLine = prefilled.originalLine;
    check(FstabMountDialog::applyEntry(updated, false, &err, &warn), "applyEntry edición sin error: " + err);
    const QString afterEdit = readFile(fstab);
    check(afterEdit.contains(QStringLiteral("# comment")), "conserva comentarios");
    check(afterEdit.contains(formatFstabLine(updated)), "escribe línea actualizada");
    check(!afterEdit.contains(prefilled.originalLine), "reemplaza la línea anterior");
    check(afterEdit.split(QLatin1Char('\n')).size() == 3, "no duplica entradas");

    out() << "\n== Validación ==\n";
    // Rechazo de ruta relativa en el diálogo: el error se muestra sin accept().
    FstabMountDialog invalid(QStringLiteral("/dev/sdz2"), QStringLiteral("Test"), nullptr);
    // El primer QLineEdit del formulario es el punto de montaje.
    const auto edits = invalid.findChildren<QLineEdit *>();
    if (!edits.isEmpty()) {
        edits.first()->setText(QStringLiteral("mnt/relativa"));
    }
    QString validationError;
    check(!invalid.validate(&validationError) && validationError.contains(QStringLiteral("absoluta")),
          "rechaza punto de montaje relativo: " + validationError);
    edits.first()->setText(QStringLiteral("/mnt/con espacio"));
    check(!invalid.validate(&validationError) && validationError.contains(QStringLiteral("espacios")),
          "rechaza espacios en el punto de montaje");
    check(readFile(fstab) == afterEdit, "fstab intacto tras validación fallida");

    out() << QStringLiteral("\nResultado: %1 OK, %2 fallos\n").arg(g_pass).arg(g_fail);
    return g_fail == 0 ? 0 : 1;
}
