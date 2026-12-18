#include "contextmenu.h"

#include <QAction>
#include <QColor>
#include <QFont>
#include <QKeySequence>
#include <QMenu>
#include <QPalette>
#include <QVariant>

#include "roundedmenu.h"
#include "theme.h"

using namespace theme;

namespace {

QColor opaque(QColor c)
{
    c.setAlpha(255);
    return c;
}

QIcon makeIcon(const QString &name, const QColor &color)
{
    return QIcon(iconPixmap(name, color, 16));
}

} // namespace

ContextMenu::ContextMenu(QObject *parent)
    : QObject(parent)
{
}

QString ContextMenu::styleSheet()
{
    const Palette p = pal();
    const QString card = opaque(p.card).name(QColor::HexRgb);
    const QString line = opaque(p.lineStrong).name(QColor::HexRgb);
    const QString lineSoft = opaque(p.line).name(QColor::HexRgb);
    const QString text = opaque(p.text).name(QColor::HexRgb);
    const QString dim = opaque(p.dim).name(QColor::HexRgb);
    const QString selBg = opaque(p.accentBg).name(QColor::HexRgb);
    const QString selText = opaque(p.text).name(QColor::HexRgb);
    // El menú usa fondo sólido (sin alfa) para que no se vea blanco ni transparente.
    return QStringLiteral(
        "QMenu { background-color: %1; border: 1px solid %2; padding: 6px 0px; color: %3; }"
        "QMenu::item { padding: 7px 30px 7px 34px; margin: 1px 6px; border-radius: 5px;"
        " background-color: transparent; color: %3; }"
        "QMenu::item:selected { background-color: %4; color: %5; }"
        "QMenu::item:disabled { color: %6; }"
        "QMenu::icon { position: absolute; left: 12px; }"
        "QMenu::separator { height: 1px; background: %7; margin: 5px 10px; }")
        .arg(card, line, text, selBg, selText, dim, lineSoft);
}

void ContextMenu::applyMenuStyle(QMenu &menu)
{
    menu.setFont(uiFont(13));
    if (auto *rounded = qobject_cast<RoundedMenu *>(&menu)) {
        rounded->applyRoundedStyle();
        return;
    }
    const Palette p = pal();
    QPalette qp = menu.palette();
    qp.setColor(QPalette::Window, opaque(p.card));
    qp.setColor(QPalette::WindowText, opaque(p.text));
    qp.setColor(QPalette::Text, opaque(p.text));
    qp.setColor(QPalette::Button, opaque(p.card));
    qp.setColor(QPalette::ButtonText, opaque(p.text));
    qp.setColor(QPalette::Highlight, opaque(p.accentBg));
    qp.setColor(QPalette::HighlightedText, opaque(p.text));
    qp.setColor(QPalette::Disabled, QPalette::Text, opaque(p.dim));
    qp.setColor(QPalette::Disabled, QPalette::WindowText, opaque(p.dim));
    menu.setPalette(qp);
    menu.setStyleSheet(styleSheet());
    menu.setAttribute(Qt::WA_TranslucentBackground, true);
}


QMenu *ContextMenu::buildMenu(QWidget *parent, const State &state)
{
    const Palette p = pal();
    const QColor textColor = opaque(p.text);
    const QColor dimColor = opaque(p.dim);
    const QColor dangerColor = opaque(p.danger);
    const QColor accentColor = opaque(p.accent);

    auto *menu = new RoundedMenu(parent);
    menu->setObjectName(QStringLiteral("fileContextMenu"));
    applyMenuStyle(*menu);

    auto addAction = [&](FileAction action, const QString &label, const QString &iconName,
                         const QColor &iconColor, const QKeySequence &shortcut = QKeySequence(),
                         bool enabled = true) -> QAction * {
        QAction *act = menu->addAction(makeIcon(iconName, iconColor), label);
        act->setData(QVariant::fromValue(int(action)));
        if (!shortcut.isEmpty())
            act->setShortcut(shortcut);
        act->setEnabled(enabled);
        return act;
    };
    auto addSeparator = [&]() { menu->addSeparator(); };

    const int count = state.selectedPaths.size();
    const bool onItem = state.onItem && count > 0;
    const bool single = count == 1;

    if (onItem) {
        addAction(FileAction::Open, QStringLiteral("Abrir"), QStringLiteral("i-act-open"), accentColor,
                  QKeySequence(Qt::Key_Return), count > 0);
        if (single && !state.itemIsDir)
            addAction(FileAction::OpenWith, QStringLiteral("Abrir con…"), QStringLiteral("i-act-openwith"), textColor);
        if (single && state.isoSelected) {
            if (state.isoMounted)
                addAction(FileAction::UnmountIso, QStringLiteral("Desmontar ISO"), QStringLiteral("i-drive"), textColor);
            else
                addAction(FileAction::MountIso, QStringLiteral("Montar ISO (solo lectura)"), QStringLiteral("i-archive"), accentColor);
        }
        addSeparator();

        addAction(FileAction::Copy, QStringLiteral("Copiar"),
                  QStringLiteral("i-act-copy"), textColor, QKeySequence(QKeySequence::Copy));
        addAction(FileAction::Cut, QStringLiteral("Cortar"),
                  QStringLiteral("i-act-cut"), textColor, QKeySequence(QKeySequence::Cut));
        if (state.itemIsDir) {
            addAction(FileAction::Paste, QStringLiteral("Pegar"), QStringLiteral("i-act-paste"), textColor,
                      QKeySequence(QKeySequence::Paste), state.canPaste && !state.isVirtual);
        }
        addSeparator();

        if (single) {
            addAction(FileAction::Rename, QStringLiteral("Renombrar"), QStringLiteral("i-act-rename"), textColor,
                      QKeySequence(Qt::Key_F2));
        } else {
            addAction(FileAction::BatchRename, QStringLiteral("Renombrar en lote…"), QStringLiteral("i-act-batch"), textColor,
                      QKeySequence(Qt::SHIFT | Qt::Key_F2));
        }
        addAction(FileAction::CopyLocation, QStringLiteral("Copiar ubicación"), QStringLiteral("i-act-path"), textColor,
                  QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C));
        if (state.canPin && state.itemIsDir) {
            addAction(state.pinned ? FileAction::UnpinFromPinned : FileAction::PinToPinned,
                      state.pinned ? QStringLiteral("Quitar de Pineados") : QStringLiteral("Anclar a Pineados"),
                      QStringLiteral("i-pin"), state.pinned ? accentColor : textColor);
        }
        addSeparator();

        addAction(FileAction::MoveToTrash, QStringLiteral("Mover a papelera"), QStringLiteral("i-trash"), dangerColor,
                  QKeySequence(Qt::Key_Delete));
        addAction(FileAction::Delete, QStringLiteral("Eliminar"), QStringLiteral("i-act-delete"), dangerColor,
                  QKeySequence(Qt::SHIFT | Qt::Key_Delete));
        addSeparator();

        addAction(FileAction::Properties, QStringLiteral("Propiedades"), QStringLiteral("i-act-props"), textColor,
                  QKeySequence(Qt::ALT | Qt::Key_Return));
        return menu;
    }

    // Contexto de fondo (carpeta actual).
    const bool virtualLoc = state.isVirtual;
    addAction(FileAction::Paste, QStringLiteral("Pegar"), QStringLiteral("i-act-paste"), textColor,
              QKeySequence(QKeySequence::Paste), state.canPaste && !virtualLoc);
    addAction(FileAction::NewFolder, QStringLiteral("Crear carpeta nueva"), QStringLiteral("i-act-newfolder"), textColor,
              QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N), !virtualLoc);
    if (state.canPin) {
        addAction(state.pinned ? FileAction::UnpinFromPinned : FileAction::PinToPinned,
                  state.pinned ? QStringLiteral("Quitar de Pineados") : QStringLiteral("Anclar carpeta a Pineados"),
                  QStringLiteral("i-pin"), state.pinned ? accentColor : textColor, QKeySequence(), !virtualLoc);
    }
    addSeparator();
    addAction(FileAction::SelectAll, QStringLiteral("Seleccionar todo"), QStringLiteral("i-act-selectall"), textColor,
              QKeySequence(QKeySequence::SelectAll));
    addAction(FileAction::Properties, QStringLiteral("Propiedades de la carpeta"), QStringLiteral("i-act-props"), textColor,
              QKeySequence(Qt::ALT | Qt::Key_Return), !virtualLoc);
    addSeparator();
    addAction(FileAction::Refresh, QStringLiteral("Actualizar"), QStringLiteral("i-act-refresh"), textColor,
              QKeySequence(Qt::Key_F5));
    return menu;
}

std::optional<FileAction> ContextMenu::exec(QWidget *parent, const State &state, const QPoint &globalPos)
{
    QMenu *menu = buildMenu(parent, state);
    QAction *chosen = menu->exec(globalPos);
    std::optional<FileAction> result;
    if (chosen) {
        const FileAction a = actionFor(chosen);
        if (a != FileAction::None)
            result = a;
    }
    menu->deleteLater();
    return result;
}

std::optional<FileAction> ContextMenu::execAt(QWidget *parent, const State &state, const QPoint &globalPos)
{
    const std::optional<FileAction> a = exec(parent, state, globalPos);
    if (a)
        Q_EMIT actionTriggered(*a);
    return a;
}

FileAction ContextMenu::actionFor(const QAction *action)
{
    if (!action)
        return FileAction::None;
    const QVariant data = action->data();
    if (!data.isValid())
        return FileAction::None;
    bool ok = false;
    const int value = data.toInt(&ok);
    if (!ok)
        return FileAction::None;
    return static_cast<FileAction>(value);
}

QAction *ContextMenu::findAction(QMenu *menu, FileAction action)
{
    if (!menu)
        return nullptr;
    const QList<QAction *> actions = menu->actions();
    for (QAction *a : actions) {
        if (actionFor(a) == action)
            return a;
    }
    return nullptr;
}
