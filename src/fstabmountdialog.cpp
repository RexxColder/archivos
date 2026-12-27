#include "fstabmountdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QToolButton>
#include <QVBoxLayout>

#include "theme.h"

using namespace theme;

namespace {

// Ruta de fstab; ARCHIVOS_FSTAB permite probar el diálogo con un archivo temporal.
QString fstabPath()
{
    const QString env = qEnvironmentVariable("ARCHIVOS_FSTAB");
    return env.isEmpty() ? QStringLiteral("/etc/fstab") : env;
}

QColor opaque(QColor c)
{
    c.setAlpha(255);
    return c;
}

QColor over(const QColor &fg, const QColor &bg)
{
    const qreal a = fg.alphaF();
    return QColor(int(qRound(fg.red() * a + bg.red() * (1.0 - a))),
                  int(qRound(fg.green() * a + bg.green() * (1.0 - a))),
                  int(qRound(fg.blue() * a + bg.blue() * (1.0 - a))), 255);
}

QStringList fstabLines()
{
    QFile f(fstabPath());
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
    while (!lines.isEmpty() && lines.last().isEmpty())
        lines.removeLast();
    return lines;
}

struct DeviceInfo {
    QString uuid;
    QString fsType;
    QString label;
};

DeviceInfo readDeviceInfo(const QString &dev)
{
    DeviceInfo info;
    QProcess p;
    p.start(QStringLiteral("lsblk"), {QStringLiteral("-n"), QStringLiteral("-o"),
                                      QStringLiteral("UUID,FSTYPE,LABEL"), QStringLiteral("--"), dev});
    if (p.waitForFinished(3000) && p.exitCode() == 0) {
        const QString line = QString::fromUtf8(p.readAllStandardOutput()).trimmed();
        const QStringList parts = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (parts.size() >= 1 && parts.at(0) != QLatin1String("-"))
            info.uuid = parts.at(0);
        if (parts.size() >= 2 && parts.at(1) != QLatin1String("-"))
            info.fsType = parts.at(1);
        if (parts.size() >= 3)
            info.label = parts.mid(2).join(QLatin1Char(' '));
    }
    if (info.uuid.isEmpty()) {
        p.start(QStringLiteral("blkid"), {QStringLiteral("-s"), QStringLiteral("UUID"),
                                          QStringLiteral("-o"), QStringLiteral("value"), dev});
        if (p.waitForFinished(3000) && p.exitCode() == 0)
            info.uuid = QString::fromUtf8(p.readAllStandardOutput()).trimmed();
    }
    return info;
}

QString sanitizeName(QString s)
{
    s = s.toLower().replace(QRegularExpression(QStringLiteral("[^a-z0-9_-]+")), QStringLiteral("-"));
    s.replace(QRegularExpression(QStringLiteral("^-+|-+$")), QString());
    return s;
}

QString baseMountCandidate(const QString &label, const QString &dev)
{
    QString base = sanitizeName(label.isEmpty() ? QFileInfo(dev).fileName() : label);
    if (base.isEmpty())
        base = QStringLiteral("unidad");
    return QStringLiteral("/mnt/") + base;
}

QString suggestMountPoint(const QString &label, const QString &dev)
{
    const QString candidate = baseMountCandidate(label, dev);
    QStringList used;
    for (const QString &line : fstabLines()) {
        const QString t = line.trimmed();
        if (t.isEmpty() || t.startsWith(QLatin1Char('#')))
            continue;
        const QStringList f = t.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (f.size() >= 2)
            used << f.at(1);
    }
    if (!used.contains(candidate))
        return candidate;
    const QString base = candidate.mid(5);
    for (int i = 2;; ++i) {
        const QString alt = QStringLiteral("/mnt/%1-%2").arg(base).arg(i);
        if (!used.contains(alt))
            return alt;
    }
}

FstabEntry parseFstabLine(const QString &line)
{
    FstabEntry e;
    e.originalLine = line.trimmed();
    const QStringList f = e.originalLine.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (f.size() < 2)
        return {};
    e.source = f.at(0);
    e.mountPoint = f.at(1);
    e.fsType = f.size() > 2 ? f.at(2) : QStringLiteral("auto");
    e.options = f.size() > 3 ? f.at(3) : QStringLiteral("defaults");
    e.dump = f.size() > 4 ? f.at(4).toInt() : 0;
    e.pass = f.size() > 5 ? f.at(5).toInt() : 0;
    return e;
}

FstabEntry findExistingEntry(const QString &uuid, const QString &dev, const QString &suggested)
{
    const QString uuidKey = uuid.isEmpty() ? QString() : QStringLiteral("UUID=") + uuid;
    for (const QString &line : fstabLines()) {
        const QString t = line.trimmed();
        if (t.isEmpty() || t.startsWith(QLatin1Char('#')))
            continue;
        const QStringList f = t.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (f.size() < 2)
            continue;
        if ((!uuidKey.isEmpty() && f.at(0) == uuidKey) || f.at(0) == dev || f.at(1) == suggested)
            return parseFstabLine(t);
    }
    return {};
}

bool ntfs3gAvailable()
{
    return QFileInfo::exists(QStringLiteral("/usr/bin/ntfs-3g"))
        || QFileInfo::exists(QStringLiteral("/usr/sbin/mount.ntfs-3g"))
        || QFileInfo::exists(QStringLiteral("/usr/bin/mount.ntfs-3g"))
        || QFileInfo::exists(QStringLiteral("/sbin/mount.ntfs-3g"))
        || !QStandardPaths::findExecutable(QStringLiteral("ntfs-3g")).isEmpty();
}

QString ntfs3gInstallCommand()
{
    if (QFileInfo::exists(QStringLiteral("/usr/bin/pacman")))
        return QStringLiteral("pacman -S --needed --noconfirm ntfs-3g");
    if (QFileInfo::exists(QStringLiteral("/usr/bin/apt-get")))
        return QStringLiteral("apt-get update && apt-get install -y ntfs-3g");
    if (QFileInfo::exists(QStringLiteral("/usr/bin/dnf")))
        return QStringLiteral("dnf install -y ntfs-3g");
    if (QFileInfo::exists(QStringLiteral("/usr/bin/zypper")))
        return QStringLiteral("zypper --non-interactive install ntfs-3g");
    return {};
}

QString formatLine(const FstabEntry &e)
{
    return QStringLiteral("%1  %2  %3  %4  %5 %6")
        .arg(e.source, e.mountPoint, e.fsType, e.options)
        .arg(e.dump)
        .arg(e.pass);
}

} // namespace

QString formatFstabLine(const FstabEntry &e)
{
    return formatLine(e);
}

bool FstabMountDialog::mountNow() const
{
    return m_mountNow != nullptr && m_mountNow->isChecked();
}

FstabMountDialog::FstabMountDialog(const QString &device, const QString &label, QWidget *parent)
    : QDialog(parent)
    , m_device(device)
{
    const DeviceInfo info = readDeviceInfo(device);
    const QString effectiveLabel = info.label.isEmpty() ? label : info.label;
    const FstabEntry existing = findExistingEntry(info.uuid, device, baseMountCandidate(effectiveLabel, device));
    const QString suggested = existing.originalLine.isEmpty() ? suggestMountPoint(effectiveLabel, device)
                                                              : existing.mountPoint;
    const bool editing = !existing.originalLine.isEmpty();
    m_originalLine = existing.originalLine;

    setWindowTitle(editing ? QStringLiteral("Editar auto-montaje · %1").arg(device)
                           : QStringLiteral("Agregar auto-montaje · %1").arg(device));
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
                      "QLabel#fstabTitle { font-size: 16px; font-weight: 600; }"
                      "QLabel#fstabHint, QLabel#fstabError { color: %3; font-size: 11px; }"
                      "QLabel#fstabError { color: %9; font-weight: 500; }"
                      "QLabel#fstabPreview { background-color: %4; border: 1px solid %5; border-radius: 8px;"
                      " padding: 9px 10px; color: %2; font-family: monospace; font-size: 12px; }"
                      "QLineEdit, QComboBox, QSpinBox { background-color: %4; color: %2; border: 1px solid %5;"
                      " border-radius: 7px; padding: 6px 9px; font-size: 13px; selection-background-color: %6; }"
                      "QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border: 1px solid %6; }"
                      "QComboBox QAbstractItemView { background-color: %4; color: %2; border: 1px solid %5;"
                      " selection-background-color: %7; }"
                      "QToolButton, QPushButton { background-color: %4; color: %2; border: 1px solid %5;"
                      " border-radius: 7px; padding: 6px 14px; font-size: 13px; }"
                      "QToolButton:hover, QPushButton:hover { background-color: %8; border-color: %10; }"
                      "QPushButton#fstabSave { background-color: %6; color: %11; border: 1px solid %6; font-weight: 600; }"
                      "QCheckBox { color: %2; font-size: 12px; }")
                      .arg(bg, fg, dim, pill, line, accent, col(c.accentBg), hover,
                           col(c.danger), lineStrong, accentText));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 18, 20, 16);
    layout->setSpacing(10);

    const QString titleText = label.isEmpty() ? device : QStringLiteral("%1 · %2").arg(device, label);
    auto *title = new QLabel(editing ? QStringLiteral("Editar auto-montaje")
                                     : QStringLiteral("Agregar auto-montaje"), this);
    title->setObjectName(QStringLiteral("fstabTitle"));
    layout->addWidget(title);
    auto *hint = new QLabel(QStringLiteral("Unidad: %1 · se edita /etc/fstab (requiere root)").arg(titleText), this);
    hint->setObjectName(QStringLiteral("fstabHint"));
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto *form = new QFormLayout;
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(8);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    m_source = new QComboBox(this);
    if (!info.uuid.isEmpty())
        m_source->addItem(QStringLiteral("UUID=") + info.uuid, QStringLiteral("UUID=") + info.uuid);
    m_source->addItem(device, device);
    if (!existing.source.isEmpty() && m_source->findData(existing.source) < 0)
        m_source->addItem(existing.source, existing.source);
    const int srcIdx = m_source->findData(existing.originalLine.isEmpty() ? QString() : existing.source);
    m_source->setCurrentIndex(srcIdx >= 0 ? srcIdx : 0);
    connect(m_source, &QComboBox::currentIndexChanged, this, &FstabMountDialog::updatePreview);
    form->addRow(QStringLiteral("Dispositivo"), m_source);

    auto *mpRow = new QHBoxLayout;
    mpRow->setSpacing(6);
    m_mountPoint = new QLineEdit(existing.originalLine.isEmpty() ? suggested : existing.mountPoint, this);
    m_mountPoint->setPlaceholderText(QStringLiteral("/mnt/nombre"));
    connect(m_mountPoint, &QLineEdit::textChanged, this, &FstabMountDialog::updatePreview);
    mpRow->addWidget(m_mountPoint, 1);
    auto *browse = new QToolButton(this);
    browse->setText(QStringLiteral("…"));
    browse->setToolTip(QStringLiteral("Elegir carpeta existente"));
    browse->setFixedWidth(32);
    connect(browse, &QToolButton::clicked, this, [this]() {
        const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Punto de montaje"),
                                                               m_mountPoint->text().isEmpty() ? QStringLiteral("/mnt") : m_mountPoint->text());
        if (!dir.isEmpty())
            m_mountPoint->setText(dir);
    });
    mpRow->addWidget(browse);
    form->addRow(QStringLiteral("Montaje"), mpRow);

    m_fsType = new QComboBox(this);
    m_fsType->setEditable(true);
    const QStringList types = {QStringLiteral("auto"), QStringLiteral("ext4"), QStringLiteral("ext3"),
                               QStringLiteral("ext2"), QStringLiteral("xfs"), QStringLiteral("btrfs"),
                               QStringLiteral("ntfs3"), QStringLiteral("ntfs-3g"), QStringLiteral("vfat"),
                               QStringLiteral("exfat"), QStringLiteral("f2fs"), QStringLiteral("udf"),
                               QStringLiteral("iso9660")};
    m_fsType->addItems(types);
    QString fs = existing.originalLine.isEmpty()
                      ? (info.fsType.isEmpty() ? QStringLiteral("auto") : info.fsType)
                      : existing.fsType;
    // blkid suele reportar "ntfs"; en kernels modernos el driver es ntfs3.
    if (existing.originalLine.isEmpty() && fs.compare(QStringLiteral("ntfs"), Qt::CaseInsensitive) == 0)
        fs = QStringLiteral("ntfs3");
    const int fsIdx = m_fsType->findText(fs);
    m_fsType->setCurrentIndex(fsIdx >= 0 ? fsIdx : 0);
    if (fsIdx < 0)
        m_fsType->setCurrentText(fs);
    connect(m_fsType, &QComboBox::currentTextChanged, this, [this](const QString &t) {
        applyFsPreset(t);
        updatePreview();
    });
    form->addRow(QStringLiteral("Sistema"), m_fsType);

    m_options = new QLineEdit(existing.originalLine.isEmpty() ? QStringLiteral("defaults,nofail")
                                                              : existing.options,
                              this);
    m_options->setPlaceholderText(QStringLiteral("defaults,nofail,uid=1000,gid=1000"));
    connect(m_options, &QLineEdit::textChanged, this, &FstabMountDialog::updatePreview);
    form->addRow(QStringLiteral("Opciones"), m_options);

    m_fsHint = new QLabel(this);
    m_fsHint->setObjectName(QStringLiteral("fstabHint"));
    m_fsHint->setWordWrap(true);
    m_fsHint->setVisible(false);
    form->addRow(QString(), m_fsHint);

    m_installNtfs3g = new QPushButton(QStringLiteral("Instalar ntfs-3g…"), this);
    m_installNtfs3g->setVisible(false);
    connect(m_installNtfs3g, &QPushButton::clicked, this, &FstabMountDialog::installNtfs3g);
    form->addRow(QString(), m_installNtfs3g);

    auto *nums = new QHBoxLayout;
    nums->setSpacing(8);
    m_dump = new QSpinBox(this);
    m_dump->setRange(0, 1);
    m_dump->setValue(existing.dump);
    connect(m_dump, qOverload<int>(&QSpinBox::valueChanged), this, &FstabMountDialog::updatePreview);
    m_pass = new QSpinBox(this);
    m_pass->setRange(0, 2);
    m_pass->setValue(existing.pass);
    connect(m_pass, qOverload<int>(&QSpinBox::valueChanged), this, &FstabMountDialog::updatePreview);
    nums->addWidget(m_dump);
    nums->addWidget(new QLabel(QStringLiteral("volcado"), this));
    nums->addSpacing(12);
    nums->addWidget(m_pass);
    nums->addWidget(new QLabel(QStringLiteral("paso"), this));
    nums->addStretch(1);
    form->addRow(QStringLiteral("dump / pass"), nums);
    layout->addLayout(form);

    auto *previewRow = new QHBoxLayout;
    previewRow->setSpacing(6);
    auto *previewLabel = new QLabel(QStringLiteral("Línea en /etc/fstab (editable, tuning manual)"), this);
    previewLabel->setObjectName(QStringLiteral("fstabHint"));
    layout->addWidget(previewLabel);
    m_line = new QLineEdit(this);
    m_line->setObjectName(QStringLiteral("fstabPreview"));
    m_line->setPlaceholderText(QStringLiteral("UUID=...  /mnt/...  ntfs3  defaults,nofail  0 0"));
    QFont mono = m_line->font();
    mono.setFamily(QStringLiteral("monospace"));
    m_line->setFont(mono);
    connect(m_line, &QLineEdit::textEdited, this, [this]() { m_manualLine = true; });
    previewRow->addWidget(m_line, 1);
    auto *resetLine = new QToolButton(this);
    resetLine->setText(QStringLiteral("↺"));
    resetLine->setToolTip(QStringLiteral("Regenerar la línea desde los campos"));
    resetLine->setFixedWidth(32);
    connect(resetLine, &QToolButton::clicked, this, [this]() {
        m_manualLine = false;
        updatePreview();
    });
    previewRow->addWidget(resetLine);
    layout->addLayout(previewRow);

    m_error = new QLabel(this);
    m_error->setObjectName(QStringLiteral("fstabError"));
    m_error->setWordWrap(true);
    m_error->setVisible(false);
    layout->addWidget(m_error);

    m_mountNow = new QCheckBox(QStringLiteral("Montar la unidad ahora"), this);
    m_mountNow->setChecked(true);
    layout->addWidget(m_mountNow);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Ok, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Guardar en fstab"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Cancelar"));
    QPushButton *save = buttons->button(QDialogButtonBox::Ok);
    save->setObjectName(QStringLiteral("fstabSave"));
    save->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &FstabMountDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    applyFsPreset(m_fsType->currentText());
    // No pisar opciones de una entrada existente con presets.
    if (!existing.originalLine.isEmpty())
        m_options->setText(existing.options);
    updatePreview();
    resize(560, sizeHint().height());
}

FstabEntry FstabMountDialog::entry() const
{
    FstabEntry e;
    e.source = m_source->currentData().toString();
    if (e.source.isEmpty())
        e.source = m_source->currentText();
    e.mountPoint = m_mountPoint->text().trimmed();
    e.fsType = m_fsType->currentText().trimmed();
    e.options = m_options->text().trimmed();
    e.dump = m_dump->value();
    e.pass = m_pass->value();
    e.originalLine = m_originalLine;
    return e;
}

void FstabMountDialog::applyFsPreset(const QString &fsType)
{
    const QString t = fsType.trimmed().toLower();
    const QString cur = m_options->text().trimmed();
    const bool generic = cur.isEmpty() || cur == QStringLiteral("defaults") || cur == QStringLiteral("defaults,nofail");

    if (t == QLatin1String("ntfs3")) {
        if (generic)
            m_options->setText(QStringLiteral("defaults,nofail,uid=1000,gid=1000,dmask=022,fmask=133"));
        m_fsHint->setText(QStringLiteral("ntfs3: driver NTFS del kernel (rápido, recomendado). Opciones útiles: uid/gid, umask/dmask/fmask, windows_names, prealloc, force."));
        m_fsHint->setVisible(true);
    } else if (t == QLatin1String("ntfs-3g") || t == QLatin1String("lowntfs-3g")) {
        if (generic)
            m_options->setText(QStringLiteral("defaults,nofail,uid=1000,gid=1000,dmask=022,fmask=133,big_writes"));
        m_fsHint->setText(QStringLiteral("ntfs-3g: driver FUSE (compatibilidad máxima; requiere paquete ntfs-3g). Opciones útiles: uid/gid, umask/dmask/fmask, permissions, windows_names, big_writes, locale=."));
        m_fsHint->setVisible(true);
    } else {
        m_fsHint->setVisible(false);
    }
    updateNtfs3gWarning();
}

void FstabMountDialog::updatePreview()
{
    if (m_manualLine)
        return;
    m_line->setText(formatLine(entry()));
}

void FstabMountDialog::updateNtfs3gWarning()
{
    const QString t = m_fsType ? m_fsType->currentText().trimmed().toLower() : QString();
    const bool needs = (t == QLatin1String("ntfs-3g") || t == QLatin1String("lowntfs-3g"));
    const bool missing = needs && !ntfs3gAvailable();
    if (m_installNtfs3g) {
        m_installNtfs3g->setVisible(missing);
        m_installNtfs3g->setEnabled(missing);
    }
    if (missing && m_fsHint) {
        m_fsHint->setText(QStringLiteral("ntfs-3g no está instalado: el montaje fallará con “tipo de sistema de archivos desconocido”. Instalalo o usá ntfs3 (kernel)."));
        m_fsHint->setVisible(true);
    }
}

void FstabMountDialog::installNtfs3g()
{
    const QString cmd = ntfs3gInstallCommand();
    if (cmd.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Instalar ntfs-3g"),
                             QStringLiteral("No se detectó un gestor de paquetes compatible. Instalá el paquete «ntfs-3g» manualmente."));
        return;
    }

    const QString script = QStringLiteral("set -e\n%1\n").arg(cmd);
    QStringList argv;
    QProcess probe;
    probe.start(QStringLiteral("sudo"), {QStringLiteral("-n"), QStringLiteral("-p"), QStringLiteral(""),
                                         QStringLiteral("true")});
    const bool passwordless = probe.waitForFinished(1500) && probe.exitCode() == 0;
    if (passwordless)
        argv << QStringLiteral("sudo") << QStringLiteral("-n") << QStringLiteral("/bin/sh") << QStringLiteral("-c") << script;
    else
        argv << QStringLiteral("pkexec") << QStringLiteral("/bin/sh") << QStringLiteral("-c") << script;

    if (m_installNtfs3g) {
        m_installNtfs3g->setEnabled(false);
        m_installNtfs3g->setText(QStringLiteral("Instalando…"));
    }

    QProcess proc;
    proc.start(argv.first(), argv.mid(1));
    if (!proc.waitForStarted(5000)) {
        if (m_installNtfs3g) {
            m_installNtfs3g->setEnabled(true);
            m_installNtfs3g->setText(QStringLiteral("Instalar ntfs-3g…"));
        }
        QMessageBox::warning(this, QStringLiteral("Instalar ntfs-3g"),
                             QStringLiteral("No se pudo iniciar %1.").arg(argv.first()));
        return;
    }
    proc.waitForFinished(300000);
    const QString errOut = QString::fromUtf8(proc.readAllStandardError()).trimmed();
    const bool ok = proc.exitCode() == 0 && ntfs3gAvailable();

    if (m_installNtfs3g) {
        m_installNtfs3g->setText(ok ? QStringLiteral("ntfs-3g instalado") : QStringLiteral("Instalar ntfs-3g…"));
        m_installNtfs3g->setEnabled(!ok);
        m_installNtfs3g->setVisible(!ok);
    }

    if (ok) {
        m_fsHint->setText(QStringLiteral("ntfs-3g instalado correctamente. Ya podés montar con este tipo."));
        m_fsHint->setVisible(true);
    } else {
        QMessageBox::warning(this, QStringLiteral("Instalar ntfs-3g"),
                             QStringLiteral("No se pudo instalar ntfs-3g (%1).\n%2")
                                 .arg(argv.first(), errOut.isEmpty() ? QStringLiteral("error desconocido") : errOut.left(400)));
        updateNtfs3gWarning();
    }
}

bool FstabMountDialog::validate(QString *error) const
{
    const FstabEntry e = entry();
    const QString rawLine = m_line ? m_line->text().trimmed() : QString();
    const bool useLine = m_manualLine && !rawLine.isEmpty();
    const FstabEntry v = useLine ? parseFstabLine(rawLine) : e;
    const QString lineToCheck = useLine ? rawLine : formatLine(e);
    auto fail = [&](const QString &msg) {
        if (error)
            *error = msg;
        return false;
    };

    if (v.source.isEmpty())
        return fail(QStringLiteral("Elegí el dispositivo o UUID."));
    if (!v.mountPoint.startsWith(QLatin1Char('/')) || v.mountPoint == QStringLiteral("/"))
        return fail(QStringLiteral("El punto de montaje debe ser una ruta absoluta (p. ej. /mnt/datos)."));
    if (v.mountPoint.contains(QRegularExpression(QStringLiteral("[\\s#]"))))
        return fail(QStringLiteral("El punto de montaje no puede contener espacios ni «#» (usá \\040 en fstab)."));
    if (v.fsType.isEmpty() || v.fsType.contains(QRegularExpression(QStringLiteral("\\s"))))
        return fail(QStringLiteral("El sistema de archivos no es válido."));
    if (v.options.isEmpty() || v.options.contains(QRegularExpression(QStringLiteral("\\s"))))
        return fail(QStringLiteral("Las opciones no pueden estar vacías ni tener espacios."));

    for (const QString &raw : fstabLines()) {
        const QString t = raw.trimmed();
        if (t.isEmpty() || t.startsWith(QLatin1Char('#')))
            continue;
        if (!m_originalLine.isEmpty() && t == m_originalLine.trimmed())
            continue;
        if (t == lineToCheck)
            continue;
        const QStringList f = t.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (f.size() >= 2 && (f.at(0) == v.source || f.at(1) == v.mountPoint))
            return fail(QStringLiteral("Ya existe otra entrada en /etc/fstab para este dispositivo o punto de montaje:\n%1").arg(t));
    }
    return true;
}

bool FstabMountDialog::applyEntry(const FstabEntry &e, bool mountNow, QString *error, QString *warning)
{
    if (warning)
        warning->clear();
    const QString line = formatLine(e);
    QStringList out;
    bool replaced = false;
    for (const QString &raw : fstabLines()) {
        const QString t = raw.trimmed();
        if (!e.originalLine.isEmpty() && t == e.originalLine.trimmed()) {
            if (!replaced) {
                out << line;
                replaced = true;
            }
            continue;
        }
        out << raw;
    }
    if (!replaced && !out.contains(line))
        out << line;

    const QByteArray content = out.join(QLatin1Char('\n')).toUtf8() + '\n';
    if (qEnvironmentVariableIsSet("ARCHIVOS_FSTAB")) {
        QFile f(fstabPath());
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            if (error)
                *error = QStringLiteral("No se pudo escribir %1: %2").arg(fstabPath(), f.errorString());
            return false;
        }
        f.write(content);
        f.close();
        return true;
    }

    QTemporaryFile tmp;
    if (!tmp.open()) {
        if (error)
            *error = QStringLiteral("No se pudo crear el archivo temporal.");
        return false;
    }
    tmp.write(content);
    tmp.flush();

    const QString script = QStringLiteral(
        "set -e\n"
        "cp -a /etc/fstab \"/etc/fstab.bak-archivos-$(date +%Y%m%d%H%M%S)\"\n"
        "install -m 0644 \"$1\" /etc/fstab.archivos.new\n"
        "mv -f /etc/fstab.archivos.new /etc/fstab\n"
        "mkdir -p -- \"$2\"\n"
        "if [ \"$3\" = \"1\" ]; then mount -- \"$2\" || echo \"MOUNT_WARNING\" >&2; fi\n");

    QStringList argv;
    QProcess probe;
    probe.start(QStringLiteral("sudo"), {QStringLiteral("-n"), QStringLiteral("-p"), QStringLiteral(""),
                                         QStringLiteral("true")});
    const bool passwordless = probe.waitForFinished(1500) && probe.exitCode() == 0;
    if (passwordless)
        argv << QStringLiteral("sudo") << QStringLiteral("-n") << QStringLiteral("/bin/sh")
             << QStringLiteral("-c") << script << QStringLiteral("_") << tmp.fileName()
             << e.mountPoint << (mountNow ? QStringLiteral("1") : QStringLiteral("0"));
    else
        argv << QStringLiteral("pkexec") << QStringLiteral("/bin/sh")
             << QStringLiteral("-c") << script << QStringLiteral("_") << tmp.fileName()
             << e.mountPoint << (mountNow ? QStringLiteral("1") : QStringLiteral("0"));

    QProcess proc;
    proc.start(argv.first(), argv.mid(1));
    if (!proc.waitForStarted(5000)) {
        if (error)
            *error = QStringLiteral("No se pudo ejecutar %1 para escribir /etc/fstab.").arg(argv.first());
        return false;
    }
    proc.waitForFinished(60000);
    const QString errOut = QString::fromUtf8(proc.readAllStandardError()).trimmed();
    if (proc.exitCode() != 0) {
        if (error) {
            *error = (!passwordless && proc.exitCode() == 127)
                         ? QStringLiteral("Se canceló la autenticación o polkit no está disponible. "
                                          "Para aplicarlo manualmente agregá esta línea a /etc/fstab:\n%1")
                               .arg(line)
                         : QStringLiteral("No se pudo actualizar /etc/fstab (%1): %2")
                               .arg(argv.first(), errOut.isEmpty() ? QStringLiteral("error desconocido") : errOut);
        }
        return false;
    }
    if (warning && errOut.contains(QStringLiteral("MOUNT_WARNING"))) {
        // mount prints its reason before/after our marker; keep a compact message
        QString reason = errOut;
        reason.remove(QStringLiteral("MOUNT_WARNING"));
        reason = reason.trimmed();
        *warning = QStringLiteral("/etc/fstab actualizado, pero no se pudo montar ahora%1.")
                       .arg(reason.isEmpty() ? QString() : QStringLiteral(": ") + reason);
    }
    return true;
}

void FstabMountDialog::accept()
{
    QString error, warning;
    if (!validate(&error)) {
        m_error->setText(error);
        m_error->setVisible(true);
        return;
    }
    m_error->setVisible(false);

    FstabEntry e = entry();
    const QString line = m_line ? m_line->text().trimmed() : QString();
    if (m_manualLine && !line.isEmpty()) {
        const FstabEntry parsed = parseFstabLine(line);
        if (!parsed.source.isEmpty() && !parsed.mountPoint.isEmpty()) {
            e.source = parsed.source;
            e.mountPoint = parsed.mountPoint;
            e.fsType = parsed.fsType;
            e.options = parsed.options;
            e.dump = parsed.dump;
            e.pass = parsed.pass;
        }
    }
    e.originalLine = m_originalLine;

    if (!applyEntry(e, mountNow(), &error, &warning)) {
        m_error->setText(error);
        m_error->setVisible(true);
        return;
    }
    QDialog::accept();
    if (!warning.isEmpty())
        QMessageBox::warning(parentWidget(), QStringLiteral("Auto-montaje guardado"), warning);
}
