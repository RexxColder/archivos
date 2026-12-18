#include "propertiesdialog.h"

#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMimeDatabase>
#include <QPushButton>
#include <QSet>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include "theme.h"

using namespace theme;

namespace {

QColor opaque(QColor c)
{
    c.setAlpha(255);
    return c;
}

void walkDir(const QString &dirPath, FileSizeResult &out, const std::atomic_bool *cancel)
{
    if (cancel && cancel->load(std::memory_order_relaxed)) {
        out.cancelled = true;
        return;
    }
    const QFileInfoList entries = QDir(dirPath).entryInfoList(
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::NoSort);
    for (const QFileInfo &fi : entries) {
        if (cancel && cancel->load(std::memory_order_relaxed)) {
            out.cancelled = true;
            return;
        }
        if (fi.isSymLink()) {
            out.files += 1;
            continue;
        }
        if (fi.isDir()) {
            out.dirs += 1;
            walkDir(fi.absoluteFilePath(), out, cancel);
            if (out.cancelled)
                return;
        } else {
            out.files += 1;
            if (fi.size() > 0)
                out.bytes += qulonglong(fi.size());
        }
    }
}

QString formatDate(const QDateTime &dt)
{
    if (!dt.isValid())
        return QStringLiteral("No disponible");
    return QLocale().toString(dt.toLocalTime(), QLocale::ShortFormat);
}

QDateTime validBirthTime(const QFileInfo &fi)
{
    const QDateTime birth = fi.birthTime();
    if (birth.isValid())
        return birth;
    return fi.metadataChangeTime();
}

QString permissionBits(const QFileInfo &fi)
{
    QString bits;
    auto add = [&](QFileDevice::Permission p, QChar ch) { bits.append(fi.permission(p) ? ch : QLatin1Char('-')); };
    add(QFileDevice::ReadOwner, QLatin1Char('r'));
    add(QFileDevice::WriteOwner, QLatin1Char('w'));
    add(QFileDevice::ExeOwner, QLatin1Char('x'));
    add(QFileDevice::ReadGroup, QLatin1Char('r'));
    add(QFileDevice::WriteGroup, QLatin1Char('w'));
    add(QFileDevice::ExeGroup, QLatin1Char('x'));
    add(QFileDevice::ReadOther, QLatin1Char('r'));
    add(QFileDevice::WriteOther, QLatin1Char('w'));
    add(QFileDevice::ExeOther, QLatin1Char('x'));
    return bits;
}

QString permissionsDescription(const QFileInfo &fi)
{
    QStringList labels;
    if (fi.isReadable())
        labels << QStringLiteral("Lectura");
    if (fi.isWritable())
        labels << QStringLiteral("Escritura");
    if (fi.isExecutable())
        labels << QStringLiteral("Ejecución");
    const QString text = labels.isEmpty() ? QStringLiteral("Sin permisos") : labels.join(QStringLiteral(", "));
    return QStringLiteral("%1 (%2)").arg(text, permissionBits(fi));
}

struct IconPick {
    QString icon;
    QColor color;
};

QString countLabel(int n, const QString &singular, const QString &plural)
{
    return QStringLiteral("%1 %2").arg(n).arg(n == 1 ? singular : plural);
}

IconPick pickIcon(const QString &path, bool isDir)
{
    const Palette &c = pal();
    if (isDir)
        return {QStringLiteral("i-folder"), c.fileFolder};
    QMimeDatabase db;
    const QMimeType mt = db.mimeTypeForFile(path, QMimeDatabase::MatchDefault);
    const QString mime = mt.name();
    const QString name = QFileInfo(path).fileName();
    if (mime.startsWith(QLatin1String("image/")))
        return {QStringLiteral("i-image"), c.fileImage};
    if (mime.startsWith(QLatin1String("video/")))
        return {QStringLiteral("i-play"), c.fileVideo};
    if (mime.startsWith(QLatin1String("audio/")))
        return {QStringLiteral("i-music"), c.fileMusic};
    if (mime.contains(QLatin1String("zip")) || mime.contains(QLatin1String("compressed"))
        || mime.contains(QLatin1String("7z")) || mime.contains(QLatin1String("tar"))
        || mime.contains(QLatin1String("zstd")) || mime.contains(QLatin1String("rar"))
        || mime.contains(QLatin1String("x-iso"))) {
        return {QStringLiteral("i-archive"), c.fileArchive};
    }
    if (mime.contains(QLatin1String("spreadsheet")) || mime.contains(QLatin1String("excel"))
        || name.endsWith(QLatin1String(".xlsx"), Qt::CaseInsensitive)) {
        return {QStringLiteral("i-sheet"), c.fileSheet};
    }
    if (mime.startsWith(QLatin1String("text/x-")) || mime.contains(QLatin1String("json"))
        || mime.contains(QLatin1String("xml")) || mime.contains(QLatin1String("shellscript"))
        || mime.contains(QLatin1String("python")) || mime.contains(QLatin1String("javascript"))) {
        return {QStringLiteral("i-code"), c.fileCode};
    }
    return {QStringLiteral("i-file"), c.fileDoc};
}

QString mimeDescription(const QFileInfo &fi)
{
    if (fi.isDir())
        return QStringLiteral("Carpeta (inode/directory)");
    QMimeDatabase db;
    const QMimeType mt = db.mimeTypeForFile(fi.absoluteFilePath(), QMimeDatabase::MatchDefault);
    const QString comment = mt.comment();
    if (comment.isEmpty())
        return mt.name();
    return QStringLiteral("%1 (%2)").arg(comment, mt.name());
}

} // namespace

FileSizeResult FileSizeUtils::computeSize(const QStringList &paths, const std::atomic_bool *cancel)
{
    FileSizeResult out;
    auto cancelled = [cancel]() { return cancel && cancel->load(std::memory_order_relaxed); };
    if (cancelled()) {
        out.cancelled = true;
        return out;
    }
    for (const QString &path : paths) {
        if (cancelled()) {
            out.cancelled = true;
            return out;
        }
        const QFileInfo fi(path);
        if (fi.isSymLink()) {
            out.files += 1; // no se sigue el enlace
            continue;
        }
        if (fi.isDir()) {
            walkDir(fi.absoluteFilePath(), out, cancel);
            if (out.cancelled)
                return out;
        } else if (fi.exists()) {
            out.files += 1;
            if (fi.size() > 0)
                out.bytes += qulonglong(fi.size());
        }
    }
    return out;
}

PropertiesDialog::PropertiesDialog(const QStringList &paths, QWidget *parent)
    : QDialog(parent)
    , m_paths(paths)
{
    setObjectName(QStringLiteral("propertiesDialog"));
    setWindowTitle(m_paths.size() == 1 ? QStringLiteral("Propiedades") : QStringLiteral("Propiedades (%1 elementos)").arg(m_paths.size()));
    setModal(false);
    setMinimumWidth(540);
    setSizeGripEnabled(false);
    m_multi = m_paths.size() > 1;

    buildUi();
    applyStyle();

    // Tamaño: cálculo directo para archivos; asíncrono si hay carpetas.
    bool anyDir = false;
    for (const QString &p : m_paths) {
        const QFileInfo fi(p);
        if (fi.isDir() && !fi.isSymLink()) {
            anyDir = true;
            break;
        }
    }
    if (anyDir) {
        m_sizePending = true;
        if (m_sizeValue)
            m_sizeValue->setText(QStringLiteral("Calculando…"));
        startSizeCalculation();
    } else {
        const FileSizeResult r = FileSizeUtils::computeSize(m_paths);
        m_sizePending = false;
        updateSizeLabel(r);
    }
}

PropertiesDialog::~PropertiesDialog()
{
    if (m_cancel)
        m_cancel->store(true, std::memory_order_relaxed);
    if (m_watcher) {
        m_watcher->disconnect(this);
        m_watcher->cancel();
    }
}

PropertiesDialog *PropertiesDialog::showFor(const QStringList &paths, QWidget *parent)
{
    if (paths.isEmpty())
        return nullptr;
    auto *dlg = new PropertiesDialog(paths, parent);
    dlg->setAttribute(Qt::WA_DeleteOnClose, true);
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
    return dlg;
}

QString PropertiesDialog::sizeText() const
{
    return m_sizeValue ? m_sizeValue->text() : QString();
}

QLabel *PropertiesDialog::addRow(const QString &key, const QString &value, bool selectable, const QString &objectName)
{
    auto *grid = qobject_cast<QGridLayout *>(layout());
    // El layout raíz es un QVBoxLayout con el QGridLayout en el índice 2.
    if (!grid) {
        if (auto *root = qobject_cast<QVBoxLayout *>(layout())) {
            for (int i = 0; i < root->count(); ++i) {
                if (auto *g = qobject_cast<QGridLayout *>(root->itemAt(i)->layout())) {
                    grid = g;
                    break;
                }
            }
        }
    }
    auto *keyLabel = new QLabel(key, this);
    keyLabel->setObjectName(QStringLiteral("propKey"));
    keyLabel->setFont(uiFont(12));
    keyLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    auto *valueLabel = new QLabel(value, this);
    valueLabel->setObjectName(objectName.isEmpty() ? QStringLiteral("propValue") : objectName);
    valueLabel->setFont(uiFont(12));
    valueLabel->setWordWrap(true);
    valueLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    if (selectable)
        valueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (grid) {
        const int row = grid->rowCount();
        grid->addWidget(keyLabel, row, 0);
        grid->addWidget(valueLabel, row, 1);
    }
    return valueLabel;
}

void PropertiesDialog::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(22, 20, 22, 18);
    root->setSpacing(14);

    bool allDirs = true;
    for (const QString &p : m_paths) {
        if (!QFileInfo(p).isDir()) {
            allDirs = false;
            break;
        }
    }
    IconPick ip;
    QString title;
    QString subtitle;
    if (m_multi) {
        ip.icon = allDirs ? QStringLiteral("i-folder") : QStringLiteral("i-layers");
        ip.color = allDirs ? pal().fileFolder : pal().text2;
        title = QStringLiteral("%1 elementos seleccionados").arg(m_paths.size());
        int dirs = 0;
        for (const QString &p : m_paths) {
            if (QFileInfo(p).isDir())
                ++dirs;
        }
        const int files = m_paths.size() - dirs;
        QStringList parts;
        if (dirs > 0)
            parts << countLabel(dirs, QStringLiteral("carpeta"), QStringLiteral("carpetas"));
        if (files > 0)
            parts << countLabel(files, QStringLiteral("archivo"), QStringLiteral("archivos"));
        subtitle = parts.join(QStringLiteral(" · "));
    } else {
        const QFileInfo fi(m_paths.value(0));
        ip = pickIcon(fi.absoluteFilePath(), fi.isDir());
        title = fi.fileName().isEmpty() ? fi.absoluteFilePath() : fi.fileName();
        subtitle = mimeDescription(fi);
    }

    // Encabezado
    auto *header = new QHBoxLayout;
    header->setSpacing(14);
    m_iconLabel = new QLabel(this);
    m_iconLabel->setObjectName(QStringLiteral("iconLabel"));
    m_iconLabel->setFixedSize(54, 54);
    m_iconLabel->setAlignment(Qt::AlignCenter);
    m_iconLabel->setPixmap(iconPixmap(ip.icon, ip.color, 46));
    auto *titles = new QVBoxLayout;
    titles->setSpacing(2);
    m_nameLabel = new QLabel(title, this);
    m_nameLabel->setObjectName(QStringLiteral("nameLabel"));
    m_nameLabel->setFont(uiFont(17, QFont::DemiBold));
    m_nameLabel->setWordWrap(true);
    m_nameLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_subtitle = new QLabel(subtitle, this);
    m_subtitle->setObjectName(QStringLiteral("subTitle"));
    m_subtitle->setFont(uiFont(11));
    m_subtitle->setWordWrap(true);
    titles->addWidget(m_nameLabel);
    titles->addWidget(m_subtitle);
    titles->addStretch(1);
    header->addWidget(m_iconLabel, 0, Qt::AlignTop);
    header->addLayout(titles, 1);
    root->addLayout(header);

    auto *sep = new QFrame(this);
    sep->setObjectName(QStringLiteral("separator"));
    sep->setFrameShape(QFrame::NoFrame);
    sep->setFixedHeight(1);
    root->addWidget(sep);

    // Filas de propiedades
    auto *grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(18);
    grid->setVerticalSpacing(10);
    grid->setColumnStretch(1, 1);
    grid->setColumnMinimumWidth(0, 120);
    // Placeholder: addRow busca el primer QGridLayout del layout raíz.
    root->addLayout(grid);

    if (!m_multi) {
        const QFileInfo fi(m_paths.value(0));
        addRow(QStringLiteral("Tipo"), mimeDescription(fi));
        addRow(QStringLiteral("Ubicación"), fi.absolutePath(), true);
        m_sizeValue = addRow(QStringLiteral("Tamaño"), QStringLiteral("—"), false, QStringLiteral("sizeValue"));
        addRow(QStringLiteral("Modificado"), formatDate(fi.lastModified()));
        addRow(QStringLiteral("Creado"), formatDate(validBirthTime(fi)));
        addRow(QStringLiteral("Accedido"), formatDate(fi.lastRead()));
        addRow(QStringLiteral("Permisos"), permissionsDescription(fi));
        const QString owner = fi.owner();
        if (!owner.isEmpty())
            addRow(QStringLiteral("Propietario"), owner);
        const QString group = fi.group();
        if (!group.isEmpty())
            addRow(QStringLiteral("Grupo"), group);
        if (fi.isSymLink()) {
            const QString target = fi.symLinkTarget();
            const QFileInfo tfi(target);
            const QString extra = (tfi.exists() || tfi.isSymLink()) ? QString() : QStringLiteral(" (destino inexistente)");
            addRow(QStringLiteral("Enlace a"), target + extra, true);
        }
    } else {
        int dirs = 0;
        QSet<QString> parents;
        QSet<QString> owners;
        QSet<QString> groups;
        QDateTime modified, created, accessed;
        bool allReadable = true, allWritable = true, anyWritable = false;
        for (const QString &p : m_paths) {
            const QFileInfo fi(p);
            if (fi.isDir())
                ++dirs;
            parents.insert(fi.absolutePath());
            if (!fi.owner().isEmpty())
                owners.insert(fi.owner());
            if (!fi.group().isEmpty())
                groups.insert(fi.group());
            if (fi.lastModified().isValid() && (!modified.isValid() || fi.lastModified() > modified))
                modified = fi.lastModified();
            const QDateTime birth = validBirthTime(fi);
            if (birth.isValid() && (!created.isValid() || birth > created))
                created = birth;
            if (fi.lastRead().isValid() && (!accessed.isValid() || fi.lastRead() > accessed))
                accessed = fi.lastRead();
            allReadable = allReadable && fi.isReadable();
            allWritable = allWritable && fi.isWritable();
            anyWritable = anyWritable || fi.isWritable();
        }
        const int files = m_paths.size() - dirs;
        addRow(QStringLiteral("Tipo"), QStringLiteral("Selección múltiple"));
        addRow(QStringLiteral("Ubicación"),
               parents.size() == 1 ? *parents.cbegin() : QStringLiteral("Varias ubicaciones"), true);
        m_sizeValue = addRow(QStringLiteral("Tamaño"), QStringLiteral("—"), false, QStringLiteral("sizeValue"));
        addRow(QStringLiteral("Modificado (más reciente)"), formatDate(modified));
        addRow(QStringLiteral("Creado (más reciente)"), formatDate(created));
        addRow(QStringLiteral("Accedido (más reciente)"), formatDate(accessed));
        QString perm;
        if (!allReadable)
            perm = QStringLiteral("Sin lectura para el usuario");
        else if (allWritable)
            perm = QStringLiteral("Lectura y escritura");
        else if (!anyWritable)
            perm = QStringLiteral("Solo lectura");
        else
            perm = QStringLiteral("Mixtos (algunos de solo lectura)");
        addRow(QStringLiteral("Permisos"), perm);
        if (owners.size() == 1)
            addRow(QStringLiteral("Propietario"), *owners.cbegin());
        else if (owners.size() > 1)
            addRow(QStringLiteral("Propietario"), QStringLiteral("Varios"));
        if (groups.size() == 1)
            addRow(QStringLiteral("Grupo"), *groups.cbegin());
        else if (groups.size() > 1)
            addRow(QStringLiteral("Grupo"), QStringLiteral("Varios"));
    }

    root->addStretch(1);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    m_closeButton = new QPushButton(QStringLiteral("Cerrar"), this);
    m_closeButton->setObjectName(QStringLiteral("closeButton"));
    m_closeButton->setFont(uiFont(12, QFont::DemiBold));
    m_closeButton->setCursor(Qt::PointingHandCursor);
    m_closeButton->setDefault(true);
    m_closeButton->setMinimumWidth(96);
    connect(m_closeButton, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(m_closeButton);
    root->addLayout(buttons);
}

void PropertiesDialog::applyStyle()
{
    if (m_applyingStyle)
        return;
    m_applyingStyle = true;
    const Palette &p = pal();
    const QString bg = opaque(p.bg).name(QColor::HexRgb);
    const QString card = opaque(p.card).name(QColor::HexRgb);
    const QString cardHover = opaque(p.cardHover).name(QColor::HexRgb);
    const QString active = opaque(p.active).name(QColor::HexRgb);
    const QString line = opaque(p.line).name(QColor::HexRgb);
    const QString text = opaque(p.text).name(QColor::HexRgb);
    const QString dim = opaque(p.dim).name(QColor::HexRgb);
    const QString accent = opaque(p.accent).name(QColor::HexRgb);
    const QString qss = QStringLiteral(
        "QDialog#propertiesDialog { background-color: %1; }"
        "QLabel { color: %2; background: transparent; }"
        "QLabel#propKey, QLabel#subTitle { color: %4; }"
        "QLabel#nameLabel { color: %2; }"
        "QFrame#separator { background-color: %5; border: 0; max-height: 1px; }"
        "QPushButton { background-color: %3; color: %2; border: 1px solid %5; border-radius: 7px;"
        " padding: 8px 20px; }"
        "QPushButton:hover { background-color: %6; border-color: %8; }"
        "QPushButton:pressed { background-color: %7; }"
        "QPushButton:focus { border-color: %8; }")
        .arg(bg, text, card, dim, line, cardHover, active, accent);
    setStyleSheet(qss);
    m_applyingStyle = false;
}

void PropertiesDialog::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange)
        applyStyle();
}

void PropertiesDialog::startSizeCalculation()
{
    auto cancelFlag = std::make_shared<std::atomic_bool>(false);
    m_cancel = cancelFlag;
    const QStringList paths = m_paths;

    auto *watcher = new QFutureWatcher<FileSizeResult>(this);
    m_watcher = watcher;
    connect(watcher, &QFutureWatcher<FileSizeResult>::finished, this, [this, watcher]() {
        if (watcher != m_watcher)
            return;
        const FileSizeResult r = watcher->result();
        watcher->deleteLater();
        if (r.cancelled)
            return;
        m_sizePending = false;
        applySizeResult(r);
        Q_EMIT sizeReady(r.bytes);
    });
    watcher->setFuture(QtConcurrent::run([paths, cancelFlag]() {
        return FileSizeUtils::computeSize(paths, cancelFlag.get());
    }));
}

void PropertiesDialog::applySizeResult(const FileSizeResult &r)
{
    updateSizeLabel(r);
}

void PropertiesDialog::updateSizeLabel(const FileSizeResult &r)
{
    if (!m_sizeValue)
        return;
    if (!m_multi) {
        const QFileInfo fi(m_paths.value(0));
        if (fi.isSymLink()) {
            m_sizeValue->setText(QStringLiteral("— (enlace simbólico)"));
            return;
        }
        if (fi.isDir()) {
            m_sizeValue->setText(QStringLiteral("%1 · %2, %3")
                                     .arg(formatSize(r.bytes),
                                          countLabel(int(r.files), QStringLiteral("archivo"), QStringLiteral("archivos")),
                                          countLabel(int(r.dirs), QStringLiteral("carpeta"), QStringLiteral("carpetas"))));
        } else {
            m_sizeValue->setText(formatSize(r.bytes));
        }
        return;
    }
    QString text = formatSize(r.bytes);
    if (r.dirs > 0) {
        text += QStringLiteral(" · %1, %2")
                    .arg(countLabel(int(r.files), QStringLiteral("archivo"), QStringLiteral("archivos")),
                         countLabel(int(r.dirs), QStringLiteral("carpeta"), QStringLiteral("carpetas")));
    }
    m_sizeValue->setText(text);
}
