#include "pinnededitdialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "theme.h"

using namespace theme;

namespace {
struct IconChoice {
    const char *icon;
    const char *label;
};

const IconChoice kChoices[] = {
    {"i-folder", "Carpeta"},
    {"i-home", "Inicio"},
    {"i-doc", "Documentos"},
    {"i-download", "Descargas"},
    {"i-image", "Imágenes"},
    {"i-music", "Música"},
    {"i-video", "Videos"},
    {"i-clock", "Recientes"},
    {"i-drive", "Disco"},
    {"i-archive", "Archivo"},
    {"i-code", "Código"},
    {"i-monitor", "Equipo"},
};
} // namespace

QStringList pinIconChoices()
{
    QStringList out;
    for (const auto &c : kChoices)
        out << QString::fromLatin1(c.icon);
    return out;
}

PinEditDialog::PinEditDialog(const PinnedEntry &entry, QWidget *parent)
    : QDialog(parent)
    , m_original(entry)
{
    setWindowTitle(QStringLiteral("Editar pineado"));
    setModal(true);
    const Palette &c = pal();
    auto opaque = [](QColor col) {
        col.setAlpha(255);
        return col;
    };
    const QString bg = opaque(c.card).name(QColor::HexRgb);
    const QString fg = opaque(c.text).name(QColor::HexRgb);
    const QString dim = opaque(c.dim).name(QColor::HexRgb);
    const QString line = opaque(c.line).name(QColor::HexRgb);
    const QString lineStrong = opaque(c.lineStrong).name(QColor::HexRgb);
    const QString hover = opaque(c.hover).name(QColor::HexRgb);
    const QString accent = opaque(c.accent).name(QColor::HexRgb);
    setStyleSheet(QStringLiteral(
                      "QDialog { background-color: %1; color: %2; }"
                      "QLabel { color: %2; font-size: 13px; }"
                      "QLabel#pinhint { color: %3; font-size: 11px; }"
                      "QLineEdit, QComboBox { background-color: %4; color: %2; border: 1px solid %5; border-radius: 7px; padding: 6px 9px; font-size: 13px; selection-background-color: %6; }"
                      "QLineEdit:focus, QComboBox:focus { border: 1px solid %6; }"
                      "QComboBox QAbstractItemView { background-color: %4; color: %2; border: 1px solid %5; selection-background-color: %7; }"
                      "QPushButton { background-color: %4; color: %2; border: 1px solid %5; border-radius: 7px; padding: 6px 16px; font-size: 13px; }"
                      "QPushButton:hover { background-color: %8; border-color: %9; }"
                      "QPushButton:default { background-color: %10; border-color: %6; color: %2; }")
                      .arg(bg, fg, dim, opaque(c.pill).name(QColor::HexRgb), line, accent,
                           opaque(c.accentBg).name(QColor::HexRgb), hover, lineStrong, opaque(c.accentBg).name(QColor::HexRgb)));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 16, 18, 14);
    layout->setSpacing(12);

    auto *title = new QLabel(QStringLiteral("Editar pineado"), this);
    QFont tf = uiFont(15, QFont::DemiBold);
    title->setFont(tf);
    layout->addWidget(title);

    auto *form = new QFormLayout;
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(10);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_labelEdit = new QLineEdit(entry.label, this);
    m_labelEdit->setPlaceholderText(QStringLiteral("Nombre visible"));
    m_labelEdit->selectAll();
    form->addRow(QStringLiteral("Nombre"), m_labelEdit);

    m_iconCombo = new QComboBox(this);
    for (const auto &ch : kChoices) {
        m_iconCombo->addItem(QIcon(iconPixmap(QString::fromLatin1(ch.icon), opaque(c.text), 16)), QString::fromUtf8(ch.label),
                             QString::fromLatin1(ch.icon));
    }
    const int idx = m_iconCombo->findData(entry.icon.isEmpty() ? QStringLiteral("i-folder") : entry.icon);
    m_iconCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    form->addRow(QStringLiteral("Ícono"), m_iconCombo);
    layout->addLayout(form);

    auto *hint = new QLabel(QStringLiteral("Ruta: %1").arg(entry.path), this);
    hint->setObjectName(QStringLiteral("pinhint"));
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Ok, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Guardar"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Cancelar"));
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    resize(420, sizeHint().height());
    m_labelEdit->setFocus();
}

PinnedEntry PinEditDialog::entry() const
{
    PinnedEntry e = m_original;
    e.label = m_labelEdit->text().trimmed();
    if (e.label.isEmpty())
        e.label = m_original.label;
    e.icon = m_iconCombo->currentData().toString();
    if (e.icon.isEmpty())
        e.icon = QStringLiteral("i-folder");
    return e;
}
