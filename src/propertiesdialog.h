#pragma once

#include <QDialog>
#include <QFutureWatcher>
#include <QPointer>
#include <QStringList>

#include <atomic>
#include <memory>

// Resultado del cálculo de tamaño (archivos + carpetas recursivas sin seguir symlinks).
struct FileSizeResult {
    qulonglong bytes = 0;
    quint64 files = 0; // archivos regulares (incluye symlinks, sin seguirlos)
    quint64 dirs = 0;  // subcarpetas recorridas (no cuenta las carpetas raíz pasadas)
    bool cancelled = false;
};

namespace FileSizeUtils {
// Cuenta bytes/archivos/carpetas de las rutas dadas. Las carpetas se recorren
// recursivamente; los enlaces simbólicos NO se siguen (se cuentan como 1 archivo, 0 bytes).
// Si cancel != nullptr se aborta apenas cancel->load() sea true (cancelación cooperativa).
FileSizeResult computeSize(const QStringList &paths, const std::atomic_bool *cancel = nullptr);
}

class QLabel;
class QPushButton;

// Diálogo de propiedades de uno o varios archivos/carpetas, con la estética de la app.
// No bloquea la UI: para carpetas (o selecciones con carpetas) el tamaño se calcula en
// un worker (QtConcurrent) y se muestra "Calculando…" hasta tenerlo. Al cerrar/destruir
// se cancela cooperativamente el cálculo y se corta la conexión con el watcher.
//
// Widgets con objectName: propertiesDialog, nameLabel, iconLabel, sizeValue, closeButton.
class PropertiesDialog : public QDialog
{
    Q_OBJECT
public:
    explicit PropertiesDialog(const QStringList &paths, QWidget *parent = nullptr);
    ~PropertiesDialog() override;

    // Crea el diálogo con WA_DeleteOnClose y lo muestra (no bloqueante). Devuelve el puntero
    // (nullptr si paths está vacío). El padre queda como dueño.
    static PropertiesDialog *showFor(const QStringList &paths, QWidget *parent = nullptr);

    bool isSizePending() const { return m_sizePending; }
    QString sizeText() const;
    QStringList paths() const { return m_paths; }

signals:
    // Se emite cuando termina el cálculo asíncrono de tamaño (no se emite si se canceló).
    void sizeReady(qulonglong bytes);

protected:
    void changeEvent(QEvent *event) override;

private:
    void buildUi();
    void applyStyle();
    void startSizeCalculation();
    void applySizeResult(const FileSizeResult &r);
    void updateSizeLabel(const FileSizeResult &r);
    QLabel *addRow(const QString &key, const QString &value, bool selectable = false, const QString &objectName = QString());

    QStringList m_paths;
    bool m_multi = false;
    bool m_sizePending = false;
    bool m_applyingStyle = false;
    QPointer<QFutureWatcher<FileSizeResult>> m_watcher;
    std::shared_ptr<std::atomic_bool> m_cancel;

    QLabel *m_iconLabel = nullptr;
    QLabel *m_nameLabel = nullptr;
    QLabel *m_subtitle = nullptr;
    QLabel *m_sizeValue = nullptr;
    QPushButton *m_closeButton = nullptr;
};
