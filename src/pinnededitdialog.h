#pragma once

#include <QDialog>
#include <QString>

#include "appsettings.h"

class QLineEdit;
class QComboBox;

class PinEditDialog : public QDialog
{
    Q_OBJECT
public:
    explicit PinEditDialog(const PinnedEntry &entry, QWidget *parent = nullptr);

    PinnedEntry entry() const;

private:
    PinnedEntry m_original;
    QLineEdit *m_labelEdit = nullptr;
    QComboBox *m_iconCombo = nullptr;
};

QStringList pinIconChoices(); // nombres internos de íconos disponibles para pineados
