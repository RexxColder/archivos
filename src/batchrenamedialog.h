#pragma once

#include <QDialog>
#include <QStringList>

#include "batchmanager.h"

class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QSpinBox;
class BatchPreviewWidget;

// Diálogo de renombrado en lote (estilo Dolphin) con vista previa y validación en vivo.
// Funciona con 1 archivo (renombrado simple) o varios. Es dueño del plan mostrado;
// al aceptar expone las rutas resultantes y emite renamed().
//
// Widgets con objectName para tests/integración:
//   patternEdit, startSpin, previewScroll, previewWidget, errorLabel,
//   renameButton, cancelButton
class BatchRenameDialog : public QDialog
{
    Q_OBJECT
public:
    explicit BatchRenameDialog(const QStringList &paths, QWidget *parent = nullptr);

    BatchPlan currentPlan() const { return m_plan; }
    QStringList resultPaths() const { return m_resultPaths; }
    QStringList sourcePaths() const { return m_paths; }

    void setPattern(const QString &pattern);
    void setStartIndex(int index);

signals:
    // Se emite justo antes de accept() cuando el renombrado se aplicó con éxito.
    void renamed(const QStringList &newPaths);

protected:
    void changeEvent(QEvent *event) override;

private:
    void buildUi();
    void updatePlan();
    void doRename();
    void applyStyle();

    QStringList m_paths;
    QStringList m_resultPaths;
    BatchPlan m_plan;
    bool m_applyingStyle = false;

    QLineEdit *m_pattern = nullptr;
    QSpinBox *m_start = nullptr;
    QLabel *m_subtitle = nullptr;
    QLabel *m_patternHint = nullptr;
    QLabel *m_previewHeader = nullptr;
    QLabel *m_errorLabel = nullptr;
    QPushButton *m_renameButton = nullptr;
    QPushButton *m_cancelButton = nullptr;
    QScrollArea *m_scroll = nullptr;
    BatchPreviewWidget *m_preview = nullptr;
};
