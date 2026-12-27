#pragma once

#include <QDialog>
#include <QString>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QToolButton;

// Diálogo para agregar o editar una entrada de auto-montaje en /etc/fstab
// desde el menú contextual de una partición sin montar.
struct FstabEntry {
    QString source;      // UUID=... o /dev/...
    QString mountPoint;  // p. ej. /mnt/datos
    QString fsType;      // ext4, ntfs3, auto, ...
    QString options;     // defaults,nofail,...
    int dump = 0;
    int pass = 0;
    QString originalLine; // línea previa en fstab, si se está editando
};

class FstabMountDialog : public QDialog
{
    Q_OBJECT
public:
    explicit FstabMountDialog(const QString &device, const QString &label, QWidget *parent = nullptr);

    FstabEntry entry() const;
    bool mountNow() const;

    // Escribe el fstab con privilegios (sudo -n o pkexec), crea el punto de
    // montaje y, si mountNow, intenta montar la unidad. Devuelve false y
    // rellena *error si no se pudo aplicar; *warning contiene avisos no fatales.
    static bool applyEntry(const FstabEntry &e, bool mountNow, QString *error, QString *warning = nullptr);
    bool validate(QString *error) const;

protected:
    void accept() override;

private:
    void updatePreview();
    void applyFsPreset(const QString &fsType);
    void updateNtfs3gWarning();
    void installNtfs3g();

    QString m_device;
    QString m_originalLine;
    bool m_manualLine = false;
    QComboBox *m_source = nullptr;
    QLineEdit *m_mountPoint = nullptr;
    QComboBox *m_fsType = nullptr;
    QLineEdit *m_options = nullptr;
    QSpinBox *m_dump = nullptr;
    QSpinBox *m_pass = nullptr;
    QCheckBox *m_mountNow = nullptr;
    QLineEdit *m_line = nullptr;
    QLabel *m_error = nullptr;
    QLabel *m_fsHint = nullptr;
    QPushButton *m_installNtfs3g = nullptr;
};

QString formatFstabLine(const FstabEntry &e);
