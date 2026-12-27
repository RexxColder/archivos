#pragma once

#include <QDialog>
#include <QString>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

class FormatDialog : public QDialog
{
    Q_OBJECT
public:
    explicit FormatDialog(const QString &device, const QString &currentLabel,
                          const QString &currentFs, bool mounted, QWidget *parent = nullptr);

    QString selectedFs() const;
    QString volumeLabel() const;
    bool quickFormat() const;

    static bool runFormat(const QString &device, const QString &fs, const QString &label,
                          bool quick, QString *error, QString *output = nullptr);
    static QString fsToolFor(const QString &fs);
    static QString packageForTool(const QString &tool);
    static bool toolAvailable(const QString &tool);

protected:
    void accept() override;

private:
    void updateUiForFs();
    void installMissingTool();

    QString m_device;
    bool m_mounted = false;
    QComboBox *m_fs = nullptr;
    QLineEdit *m_label = nullptr;
    QCheckBox *m_quick = nullptr;
    QLabel *m_warning = nullptr;
    QLabel *m_toolStatus = nullptr;
    QPushButton *m_installBtn = nullptr;
    QLabel *m_error = nullptr;
};
