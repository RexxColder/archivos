#include "formatdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QVBoxLayout>

#include "theme.h"

using namespace theme;

namespace {

QColor opaque(QColor c) { c.setAlpha(255); return c; }
QColor over(const QColor &fg, const QColor &bg)
{
    const qreal a = fg.alphaF();
    return QColor(int(qRound(fg.red() * a + bg.red() * (1.0 - a))),
                  int(qRound(fg.green() * a + bg.green() * (1.0 - a))),
                  int(qRound(fg.blue() * a + bg.blue() * (1.0 - a))), 255);
}

struct FsDef {
    QString id;
    QString label;
    QString tool;
};

const QList<FsDef> &fsDefs()
{
    static const QList<FsDef> defs = {
        {QStringLiteral("ext4"),  QStringLiteral("ext4 (Linux)"),          QStringLiteral("mkfs.ext4")},
        {QStringLiteral("btrfs"), QStringLiteral("btrfs (Linux)"),         QStringLiteral("mkfs.btrfs")},
        {QStringLiteral("fat32"), QStringLiteral("FAT32 (compatibilidad)"), QStringLiteral("mkfs.fat")},
        {QStringLiteral("exfat"), QStringLiteral("exFAT (compatibilidad)"), QStringLiteral("mkfs.exfat")},
        {QStringLiteral("ntfs"),  QStringLiteral("NTFS (Windows)"),        QStringLiteral("mkfs.ntfs")},
    };
    return defs;
}

QString displayNameFor(const QString &fs)
{
    for (const auto &d : fsDefs())
        if (d.id == fs) return d.label;
    return fs;
}

int runPrivileged(const QString &script, QString *out)
{
    QStringList argv;
    QProcess probe;
    probe.start(QStringLiteral("sudo"), {QStringLiteral("-n"), QStringLiteral("true")});
    const bool passwordless = probe.waitForFinished(1500) && probe.exitCode() == 0;
    if (passwordless)
        argv << QStringLiteral("sudo") << QStringLiteral("-n") << QStringLiteral("/bin/sh") << QStringLiteral("-c") << script;
    else
        argv << QStringLiteral("pkexec") << QStringLiteral("/bin/sh") << QStringLiteral("-c") << script;
    QProcess proc;
    proc.start(argv.first(), argv.mid(1));
    if (!proc.waitForStarted(5000)) {
        if (out) *out = QStringLiteral("No se pudo iniciar %1").arg(argv.first());
        return 127;
    }
    proc.waitForFinished(300000);
    if (out)
        *out = QString::fromUtf8(proc.readAllStandardOutput()) + QString::fromUtf8(proc.readAllStandardError());
    return proc.exitCode();
}

QString shellQuote(const QString &s)
{
    return QStringLiteral("'%1'").arg(QString(s).replace(QLatin1Char('\''), QStringLiteral("'\\''")));
}

} // namespace

QString FormatDialog::fsToolFor(const QString &fs)
{
    for (const auto &d : fsDefs())
        if (d.id == fs) return d.tool;
    return {};
}

QString FormatDialog::packageForTool(const QString &tool)
{
    if (tool == QLatin1String("mkfs.ext4")) return QStringLiteral("e2fsprogs");
    if (tool == QLatin1String("mkfs.btrfs")) return QStringLiteral("btrfs-progs");
    if (tool == QLatin1String("mkfs.fat")) return QStringLiteral("dosfstools");
    if (tool == QLatin1String("mkfs.exfat")) return QStringLiteral("exfatprogs");
    if (tool == QLatin1String("mkfs.ntfs")) return QStringLiteral("ntfsprogs");
    return {};
}

bool FormatDialog::toolAvailable(const QString &tool)
{
    if (tool.isEmpty()) return false;
    return !QStandardPaths::findExecutable(tool).isEmpty()
        || QFileInfo::exists(QStringLiteral("/usr/sbin/") + tool)
        || QFileInfo::exists(QStringLiteral("/usr/bin/") + tool);
}

FormatDialog::FormatDialog(const QString &device, const QString &currentLabel,
                           const QString &currentFs, bool mounted, QWidget *parent)
    : QDialog(parent), m_device(device), m_mounted(mounted)
{
    setWindowTitle(QStringLiteral("Formatear partición"));
    setModal(true);

    const Palette c = pal();
    const QColor base = opaque(c.card);
    auto col = [&](const QColor &x) { return over(x, base).name(QColor::HexRgb); };
    const QString bg = base.name(QColor::HexRgb);
    const QString fg = col(c.text);
    const QString dim = col(c.dim);
    const QString line = col(c.line);
    const QString lineStrong = col(c.lineStrong);
    const QString pill = col(c.pill);
    const QString hover = col(c.hover);
    const QString accent = col(c.accent);
    const QString accentText = isLight() ? QStringLiteral("#ffffff") : QStringLiteral("#101012");

    setStyleSheet(QStringLiteral(
        "QDialog { background-color: %1; color: %2; }"
        "QLabel { color: %2; font-size: 13px; background: transparent; }"
        "QLabel#fmtTitle { font-size: 16px; font-weight: 600; }"
        "QLabel#fmtHint { color: %3; font-size: 11px; }"
        "QLabel#fmtWarn { color: %9; font-size: 12px; font-weight: 500; }"
        "QLabel#fmtError { color: %9; font-size: 11px; font-weight: 500; }"
        "QLineEdit, QComboBox { background-color: %4; color: %2; border: 1px solid %5;"
        " border-radius: 7px; padding: 6px 9px; font-size: 13px; selection-background-color: %6; }"
        "QLineEdit:focus, QComboBox:focus { border: 1px solid %6; }"
        "QComboBox QAbstractItemView { background-color: %4; color: %2; border: 1px solid %5; selection-background-color: %7; }"
        "QToolButton, QPushButton { background-color: %4; color: %2; border: 1px solid %5;"
        " border-radius: 7px; padding: 6px 14px; font-size: 13px; }"
        "QToolButton:hover, QPushButton:hover { background-color: %8; border-color: %10; }"
        "QPushButton#fmtDo { background-color: %9; color: #ffffff; border: 1px solid %9; font-weight: 600; }"
        "QCheckBox { color: %2; font-size: 12px; }")
        .arg(bg, fg, dim, pill, line, accent, col(c.accentBg), hover, col(c.danger), lineStrong));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 18, 20, 16);
    layout->setSpacing(10);

    auto *title = new QLabel(QStringLiteral("Formatear partición"), this);
    title->setObjectName(QStringLiteral("fmtTitle"));
    layout->addWidget(title);

    const QString sub = currentFs.isEmpty()
        ? QStringLiteral("Dispositivo: %1").arg(device)
        : QStringLiteral("Dispositivo: %1 · actual: %2").arg(device, currentFs);
    auto *hint = new QLabel(sub, this);
    hint->setObjectName(QStringLiteral("fmtHint"));
    layout->addWidget(hint);

    m_warning = new QLabel(QStringLiteral("⚠ Esto BORRA todos los datos de %1. No se puede deshacer.").arg(device), this);
    m_warning->setObjectName(QStringLiteral("fmtWarn"));
    m_warning->setWordWrap(true);
    layout->addWidget(m_warning);

    auto *form = new QFormLayout;
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(8);

    m_fs = new QComboBox(this);
    for (const auto &d : fsDefs())
        m_fs->addItem(d.label, d.id);
    // preseleccionar el fs actual si aplica
    const QString cur = currentFs.toLower();
    for (int i = 0; i < m_fs->count(); ++i) {
        const QString id = m_fs->itemData(i).toString();
        if (cur == id || (cur == QStringLiteral("vfat") && id == QStringLiteral("fat32"))
            || (cur == QStringLiteral("fuseblk") && id == QStringLiteral("ntfs"))) {
            m_fs->setCurrentIndex(i);
            break;
        }
    }
    connect(m_fs, &QComboBox::currentIndexChanged, this, &FormatDialog::updateUiForFs);
    form->addRow(QStringLiteral("Sistema"), m_fs);

    m_label = new QLineEdit(currentLabel, this);
    m_label->setPlaceholderText(QStringLiteral("Etiqueta (opcional)"));
    form->addRow(QStringLiteral("Etiqueta"), m_label);

    m_quick = new QCheckBox(QStringLiteral("Formato rápido"), this);
    m_quick->setChecked(true);
    form->addRow(QString(), m_quick);

    m_toolStatus = new QLabel(this);
    m_toolStatus->setObjectName(QStringLiteral("fmtHint"));
    m_toolStatus->setWordWrap(true);
    form->addRow(QStringLiteral("Herramienta"), m_toolStatus);
    layout->addLayout(form);

    m_installBtn = new QPushButton(QStringLiteral("Instalar herramienta…"), this);
    m_installBtn->setVisible(false);
    connect(m_installBtn, &QPushButton::clicked, this, &FormatDialog::installMissingTool);
    layout->addWidget(m_installBtn, 0, Qt::AlignLeft);

    m_error = new QLabel(this);
    m_error->setObjectName(QStringLiteral("fmtError"));
    m_error->setWordWrap(true);
    m_error->setVisible(false);
    layout->addWidget(m_error);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Ok, this);
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Cancelar"));
    auto *ok = buttons->button(QDialogButtonBox::Ok);
    ok->setText(QStringLiteral("Formatear"));
    ok->setObjectName(QStringLiteral("fmtDo"));
    connect(buttons, &QDialogButtonBox::accepted, this, &FormatDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    updateUiForFs();
    resize(480, sizeHint().height());
}

QString FormatDialog::selectedFs() const { return m_fs->currentData().toString(); }
QString FormatDialog::volumeLabel() const { return m_label->text().trimmed(); }
bool FormatDialog::quickFormat() const { return m_quick->isChecked(); }

void FormatDialog::updateUiForFs()
{
    const QString fs = selectedFs();
    const QString tool = fsToolFor(fs);
    const bool ok = toolAvailable(tool);
    m_toolStatus->setText(ok ? QStringLiteral("%1 (disponible)").arg(tool)
                             : QStringLiteral("%1 — no instalado (se necesita para formatear %2)").arg(tool, fs));
    m_installBtn->setVisible(!ok);
    if (m_installBtn->isVisible())
        m_installBtn->setText(QStringLiteral("Instalar %1…").arg(packageForTool(tool)));
    m_error->setVisible(false);
}

void FormatDialog::installMissingTool()
{
    const QString tool = fsToolFor(selectedFs());
    const QString pkg = packageForTool(tool);
    if (pkg.isEmpty())
        return;
    QString cmd;
    if (QFileInfo::exists(QStringLiteral("/usr/bin/pacman")))
        cmd = QStringLiteral("pacman -S --needed --noconfirm %1").arg(pkg);
    else if (QFileInfo::exists(QStringLiteral("/usr/bin/apt-get")))
        cmd = QStringLiteral("apt-get update && apt-get install -y %1").arg(pkg);
    else if (QFileInfo::exists(QStringLiteral("/usr/bin/dnf")))
        cmd = QStringLiteral("dnf install -y %1").arg(pkg);
    else if (QFileInfo::exists(QStringLiteral("/usr/bin/zypper")))
        cmd = QStringLiteral("zypper --non-interactive install %1").arg(pkg);
    if (cmd.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Instalar herramienta"), QStringLiteral("No se detectó gestor de paquetes."));
        return;
    }
    m_installBtn->setEnabled(false);
    m_installBtn->setText(QStringLiteral("Instalando…"));
    QString out;
    const int rc = runPrivileged(QStringLiteral("set -e\n%1\n").arg(cmd), &out);
    m_installBtn->setEnabled(true);
    updateUiForFs();
    if (rc != 0 || !toolAvailable(tool)) {
        QMessageBox::warning(this, QStringLiteral("Instalar herramienta"),
                             QStringLiteral("No se pudo instalar %1:\n%2").arg(pkg, out.left(500)));
    }
}

bool FormatDialog::runFormat(const QString &device, const QString &fs, const QString &label,
                             bool quick, QString *error, QString *output)
{
    const QString tool = fsToolFor(fs);
    if (tool.isEmpty()) {
        if (error) *error = QStringLiteral("Sistema de archivos no soportado: %1").arg(fs);
        return false;
    }
    if (!toolAvailable(tool)) {
        if (error) *error = QStringLiteral("Falta la herramienta %1 (paquete %2).").arg(tool, packageForTool(tool));
        return false;
    }

    // Validación básica de etiqueta.
    const QString lbl = label.trimmed();
    if (fs == QLatin1String("fat32") && lbl.size() > 11) {
        if (error) *error = QStringLiteral("La etiqueta FAT32 admite máximo 11 caracteres.");
        return false;
    }

    QString cmd;
    const QString dev = shellQuote(device);
    const QString lab = shellQuote(lbl);
    if (fs == QLatin1String("ext4")) {
        cmd = QStringLiteral("mkfs.ext4 -F %1 %2")
                  .arg(lbl.isEmpty() ? QString() : QStringLiteral("-L %1").arg(lab), dev);
    } else if (fs == QLatin1String("btrfs")) {
        cmd = QStringLiteral("mkfs.btrfs -f %1 %2")
                  .arg(lbl.isEmpty() ? QString() : QStringLiteral("-L %1").arg(lab), dev);
    } else if (fs == QLatin1String("fat32")) {
        cmd = QStringLiteral("mkfs.fat -F 32 %1 %2")
                  .arg(lbl.isEmpty() ? QString() : QStringLiteral("-n %1").arg(lab), dev);
    } else if (fs == QLatin1String("exfat")) {
        cmd = QStringLiteral("mkfs.exfat %1 %2")
                  .arg(lbl.isEmpty() ? QString() : QStringLiteral("-n %1").arg(lab), dev);
    } else if (fs == QLatin1String("ntfs")) {
        cmd = QStringLiteral("mkfs.ntfs %1 %2 %3")
                  .arg(quick ? QStringLiteral("-f") : QStringLiteral("-Q"),
                       lbl.isEmpty() ? QString() : QStringLiteral("-L %1").arg(lab), dev);
    } else {
        if (error) *error = QStringLiteral("FS no soportado.");
        return false;
    }
    Q_UNUSED(quick);

    const QString script = QStringLiteral("set -e\n%1\n").arg(cmd);
    QString out;
    const int rc = runPrivileged(script, &out);
    if (output) *output = out;
    if (rc != 0) {
        if (error) *error = out.trimmed().isEmpty() ? QStringLiteral("mkfs falló (código %1)").arg(rc) : out.trimmed().left(800);
        return false;
    }
    return true;
}

void FormatDialog::accept()
{
    const QString fs = selectedFs();
    const QString tool = fsToolFor(fs);
    if (!toolAvailable(tool)) {
        m_error->setText(QStringLiteral("Falta %1. Instalalo primero.").arg(tool));
        m_error->setVisible(true);
        return;
    }
    const QString lbl = volumeLabel();
    if (fs == QLatin1String("fat32") && lbl.size() > 11) {
        m_error->setText(QStringLiteral("La etiqueta FAT32 admite máximo 11 caracteres."));
        m_error->setVisible(true);
        return;
    }

    const auto reply = QMessageBox::warning(this, QStringLiteral("Confirmar formateo"),
        QStringLiteral("Vas a FORMATEAR %1 como %2.\n\nSe van a borrar TODOS los datos.\n\n¿Confirmás?").arg(m_device, fs),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (reply != QMessageBox::Yes)
        return;

    // Desmontar si está montado.
    if (m_mounted) {
        QString out;
        const int rc = runPrivileged(QStringLiteral("umount -- %1 2>/dev/null || true").arg(shellQuote(m_device)), &out);
        Q_UNUSED(rc);
    }

    m_error->setVisible(false);
    setEnabled(false);
    QString err, out;
    const bool ok = runFormat(m_device, fs, lbl, quickFormat(), &err, &out);
    setEnabled(true);
    if (!ok) {
        m_error->setText(err);
        m_error->setVisible(true);
        return;
    }
    QDialog::accept();
    QMessageBox::information(parentWidget(), QStringLiteral("Formateo completado"),
                             QStringLiteral("%1 fue formateado como %2.").arg(m_device, fs));
}
