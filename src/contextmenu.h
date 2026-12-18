#pragma once

#include <QMetaType>
#include <QObject>
#include <QPoint>
#include <QString>
#include <QStringList>

#include <optional>

class QAction;
class QMenu;
class QWidget;

// Acciones que puede disparar el menú contextual de archivos/carpetas.
enum class FileAction {
    None = 0,
    Open,
    OpenWith,
    Copy,
    Cut,
    Paste,
    Rename,
    BatchRename,
    CopyLocation,
    MoveToTrash,
    Delete,
    Properties,
    NewFolder,
    SelectAll,
    Refresh,
    PinToPinned,
    UnpinFromPinned,
    MountIso,
    UnmountIso,
};

Q_DECLARE_METATYPE(FileAction)

// Menú contextual de archivos/carpetas con estética de la app.
//
// Uso simple (devuelve la acción elegida o nullopt si se cerró sin elegir):
//   ContextMenu::State st;
//   st.onItem = true;
//   st.selectedPaths = {"..."};
//   auto act = ContextMenu::exec(this, st, globalPos);
//   if (act) manejar(*act);
//
// Uso con señal (la clase es un QObject liviano que se puede tener como miembro):
//   auto *cm = new ContextMenu(this);
//   connect(cm, &ContextMenu::actionTriggered, this, &MiVentana::manejar);
//   cm->execAt(this, st, globalPos); // además devuelve optional<FileAction>
//
// El menú se construye según State; cada QAction lleva el FileAction en data()
// (ver ContextMenu::actionFor()).
class ContextMenu : public QObject
{
    Q_OBJECT
public:
    struct State {
        // Rutas seleccionadas (en el orden en que se quieran renombrar). Para el
        // contexto de ítem debe tener al menos la ruta clickeada.
        QStringList selectedPaths;
        bool onItem = false;    // true: click derecho sobre ítem(s); false: sobre fondo
        bool itemIsDir = false; // el ítem clickeado (para onItem) es una carpeta
        bool canPaste = false;  // hay algo en el portapapeles para pegar
        bool isVirtual = false; // vista sin carpeta local (Recientes/Papelera): sin pegar/crear/props
        bool canPin = false;    // se puede anclar la carpeta (ítem carpeta o carpeta actual local)
        bool pinned = false;    // ya está anclada en Pineados
        bool isoSelected = false; // el único ítem seleccionado es una imagen ISO local
        bool isoMounted = false;  // ese ISO ya está montado (solo aplica si isoSelected)
    };

    explicit ContextMenu(QObject *parent = nullptr);

    // Construye el QMenu (sin mostrarlo). El llamador es dueño del menú (o le pasa parent).
    static QMenu *buildMenu(QWidget *parent, const State &state);

    // Muestra el menú en globalPos de forma bloqueante y devuelve la acción elegida.
    static std::optional<FileAction> exec(QWidget *parent, const State &state, const QPoint &globalPos);

    // Igual que exec(), pero además emite actionTriggered(action) si hubo elección.
    std::optional<FileAction> execAt(QWidget *parent, const State &state, const QPoint &globalPos);

    // Muestra el QMenu (siempre con QMenu::exec, no bloquea al MainWindow más allá del menú).
    // Atributos públicos para poder reestilizar el menú después.
    static void applyMenuStyle(QMenu &menu);

    // Hoja de estilo del menú para la paleta actual (QMenu oscuro/claro coherente).
    static QString styleSheet();

    // Helpers sobre QAction (data = FileAction).
    static FileAction actionFor(const QAction *action);
    static QAction *findAction(QMenu *menu, FileAction action);

signals:
    void actionTriggered(FileAction action);
};
