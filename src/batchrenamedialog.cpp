#include "batchrenamedialog.h"

#include <QEvent>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QVBoxLayout>

#include "theme.h"

using namespace theme;

namespace {

QColor opaque(QColor c)
{
    c.setAlpha(255);
    return c;
}

} // namespace

// Lista de previsualización pintada a mano para mantener la estética de la app.
class BatchPreviewWidget : public QWidget
{
public:
    explicit BatchPreviewWidget(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("previewWidget"));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    }

    void setPlan(const BatchPlan &plan)
    {
        m_plan = plan;
        int total = 10;
        for (const BatchRenameItem &it : m_plan.items)
            total += rowHeight(it);
        if (m_plan.items.isEmpty())
            total = 90;
        m_totalHeight = total;
        setMinimumHeight(total);
        updateGeometry();
        update();
    }

    QSize sizeHint() const override
    {
        return QSize(460, qMax(90, m_totalHeight));
    }

private:
    static int rowHeight(const BatchRenameItem &it)
    {
        return it.hasError ? 44 : 32;
    }

    void paintEvent(QPaintEvent *) override
    {
        const Palette &c = pal();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.fillRect(rect(), opaque(c.list));

        const qreal w = width();
        if (m_plan.items.isEmpty()) {
            drawText(p, rect().adjusted(16, 0, -16, 0), Qt::AlignCenter, c.dim, uiFont(12),
                     m_plan.errors.isEmpty() ? QStringLiteral("Sin archivos para previsualizar.")
                                             : QStringLiteral("Corregí el patrón para ver la vista previa."));
            return;
        }

        const QFont oldFont = uiFont(12);
        const QFont newFont = uiFont(12, QFont::DemiBold);
        const QFont errFont = uiFont(10);
        const QFontMetricsF oldFm(oldFont);
        const QFontMetricsF newFm(newFont);

        const qreal padX = 14;
        const qreal arrowW = 24;
        const qreal colW = qMax<qreal>(80, (w - padX * 2 - arrowW) / 2.0);
        qreal y = 6;

        for (int i = 0; i < m_plan.items.size(); ++i) {
            const BatchRenameItem &it = m_plan.items.at(i);
            const int rh = rowHeight(it);
            const QRectF row(0, y, w, rh);
            if (i % 2 == 1)
                p.fillRect(row, opaque(c.card));
            // separador sutil
            p.setPen(QPen(QColor(c.line.red(), c.line.green(), c.line.blue(), 90), 1));
            p.drawLine(QPointF(0, y + rh - 0.5), QPointF(w, y + rh - 0.5));

            const qreal lineTop = y + 5;
            const qreal lineH = 20;
            const QRectF oldRect(padX, lineTop, colW, lineH);
            const QRectF arrowRect(padX + colW + (arrowW - 12) / 2.0, lineTop + 4, 12, 12);
            const QRectF newRect(padX + colW + arrowW, lineTop, colW, lineH);

            const QString oldText = oldFm.elidedText(it.oldName, Qt::ElideMiddle, colW);
            drawText(p, oldRect, Qt::AlignLeft | Qt::AlignVCenter, c.text2, oldFont, oldText);
            drawIcon(p, QStringLiteral("i-arrow-right"), arrowRect, c.dim);

            QString newLabel = it.newName;
            QColor newColor = it.unchanged ? c.dim : c.text;
            if (it.hasError)
                newColor = c.danger;
            if (newLabel.isEmpty())
                newLabel = QStringLiteral("—");
            const QString newText = newFm.elidedText(newLabel, Qt::ElideMiddle, colW);
            drawText(p, newRect, Qt::AlignLeft | Qt::AlignVCenter, newColor, newFont, newText);

            if (it.hasError) {
                const QRectF errRect(padX, y + 25, w - padX * 2, 16);
                const QString errText = QFontMetricsF(errFont).elidedText(it.error, Qt::ElideRight, w - padX * 2);
                drawText(p, errRect, Qt::AlignLeft | Qt::AlignVCenter, c.danger, errFont, errText);
            }
            y += rh;
        }
    }

    BatchPlan m_plan;
    int m_totalHeight = 90;
};

BatchRenameDialog::BatchRenameDialog(const QStringList &paths, QWidget *parent)
    : QDialog(parent)
    , m_paths(paths)
{
    setObjectName(QStringLiteral("batchRenameDialog"));
    setWindowTitle(paths.size() == 1 ? QStringLiteral("Renombrar") : QStringLiteral("Renombrar en lote"));
    setModal(true);
    setMinimumSize(560, 470);
    resize(620, 540);
    buildUi();
    applyStyle();

    connect(m_pattern, &QLineEdit::textChanged, this, [this]() { updatePlan(); });
    connect(m_start, qOverload<int>(&QSpinBox::valueChanged), this, [this]() { updatePlan(); });
    connect(m_cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_renameButton, &QPushButton::clicked, this, &BatchRenameDialog::doRename);

    // Patrón inicial: para 1 archivo su nombre actual; para varios, "Archivo #".
    if (m_paths.size() == 1)
        m_pattern->setText(QFileInfo(m_paths.first()).fileName());
    else
        m_pattern->setText(QStringLiteral("Archivo #"));
    updatePlan();

    m_pattern->setFocus();
    m_pattern->selectAll();
}

void BatchRenameDialog::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(22, 20, 22, 18);
    root->setSpacing(10);

    // Encabezado
    auto *header = new QHBoxLayout;
    header->setSpacing(12);
    auto *icon = new QLabel(this);
    icon->setPixmap(iconPixmap(QStringLiteral("i-act-batch"), pal().accent, 26));
    icon->setFixedSize(30, 30);
    icon->setAlignment(Qt::AlignCenter);
    auto *titles = new QVBoxLayout;
    titles->setSpacing(1);
    auto *title = new QLabel(m_paths.size() == 1 ? QStringLiteral("Renombrar") : QStringLiteral("Renombrar en lote"), this);
    title->setObjectName(QStringLiteral("dialogTitle"));
    title->setFont(uiFont(17, QFont::DemiBold));
    m_subtitle = new QLabel(this);
    m_subtitle->setObjectName(QStringLiteral("dialogSubtitle"));
    m_subtitle->setFont(uiFont(11));
    m_subtitle->setText(m_paths.size() == 1
                            ? QStringLiteral("1 archivo seleccionado")
                            : QStringLiteral("%1 archivos seleccionados").arg(m_paths.size()));
    titles->addWidget(title);
    titles->addWidget(m_subtitle);
    header->addWidget(icon, 0, Qt::AlignTop);
    header->addLayout(titles, 1);
    root->addLayout(header);

    // Patrón
    auto *patternRow = new QHBoxLayout;
    patternRow->setSpacing(10);
    auto *patternLabel = new QLabel(QStringLiteral("Patrón"), this);
    patternLabel->setFont(uiFont(12, QFont::DemiBold));
    patternLabel->setMinimumWidth(92);
    m_pattern = new QLineEdit(this);
    m_pattern->setObjectName(QStringLiteral("patternEdit"));
    m_pattern->setFont(uiFont(13));
    m_pattern->setPlaceholderText(QStringLiteral("Foto #.jpg"));
    m_pattern->setClearButtonEnabled(true);
    patternRow->addWidget(patternLabel);
    patternRow->addWidget(m_pattern, 1);
    root->addLayout(patternRow);

    m_patternHint = new QLabel(
        QStringLiteral("Usá # para la numeración consecutiva (## = 01, 001…). Si el patrón no tiene extensión, se conserva la del archivo."),
        this);
    m_patternHint->setObjectName(QStringLiteral("patternHint"));
    m_patternHint->setFont(uiFont(11));
    m_patternHint->setWordWrap(true);
    m_patternHint->setContentsMargins(102, 0, 0, 0);
    root->addWidget(m_patternHint);

    // Índice inicial
    auto *startRow = new QHBoxLayout;
    startRow->setSpacing(10);
    auto *startLabel = new QLabel(QStringLiteral("Comenzar en"), this);
    startLabel->setFont(uiFont(12, QFont::DemiBold));
    startLabel->setMinimumWidth(92);
    m_start = new QSpinBox(this);
    m_start->setObjectName(QStringLiteral("startSpin"));
    m_start->setFont(uiFont(13));
    m_start->setRange(1, 999999);
    m_start->setValue(1);
    m_start->setFixedWidth(110);
    startRow->addWidget(startLabel);
    startRow->addWidget(m_start);
    startRow->addStretch(1);
    root->addLayout(startRow);

    // Vista previa
    m_previewHeader = new QLabel(QStringLiteral("VISTA PREVIA"), this);
    m_previewHeader->setObjectName(QStringLiteral("previewHeader"));
    m_previewHeader->setFont(uiFont(10, QFont::DemiBold));
    root->addWidget(m_previewHeader);

    m_scroll = new QScrollArea(this);
    m_scroll->setObjectName(QStringLiteral("previewScroll"));
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_scroll->setMinimumHeight(190);
    m_preview = new BatchPreviewWidget(m_scroll);
    m_scroll->setWidget(m_preview);
    root->addWidget(m_scroll, 1);

    // Estado / errores
    m_errorLabel = new QLabel(this);
    m_errorLabel->setObjectName(QStringLiteral("errorLabel"));
    m_errorLabel->setFont(uiFont(11));
    m_errorLabel->setWordWrap(true);
    m_errorLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_errorLabel->setMinimumHeight(18);
    root->addWidget(m_errorLabel);

    // Botones
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    m_cancelButton = new QPushButton(QStringLiteral("Cancelar"), this);
    m_cancelButton->setObjectName(QStringLiteral("cancelButton"));
    m_cancelButton->setFont(uiFont(12, QFont::DemiBold));
    m_cancelButton->setCursor(Qt::PointingHandCursor);
    m_cancelButton->setAutoDefault(false);
    m_renameButton = new QPushButton(QStringLiteral("Renombrar"), this);
    m_renameButton->setObjectName(QStringLiteral("renameButton"));
    m_renameButton->setFont(uiFont(12, QFont::DemiBold));
    m_renameButton->setCursor(Qt::PointingHandCursor);
    m_renameButton->setDefault(true);
    buttons->addWidget(m_cancelButton);
    buttons->addWidget(m_renameButton);
    root->addLayout(buttons);
}

void BatchRenameDialog::applyStyle()
{
    if (m_applyingStyle)
        return;
    m_applyingStyle = true;
    const Palette &p = pal();
    const QString bg = opaque(p.bg).name(QColor::HexRgb);
    const QString card = opaque(p.card).name(QColor::HexRgb);
    const QString cardHover = opaque(p.cardHover).name(QColor::HexRgb);
    const QString list = opaque(p.list).name(QColor::HexRgb);
    const QString pill = opaque(p.pill).name(QColor::HexRgb);
    const QString active = opaque(p.active).name(QColor::HexRgb);
    const QString line = opaque(p.line).name(QColor::HexRgb);
    const QString text = opaque(p.text).name(QColor::HexRgb);
    const QString dim = opaque(p.dim).name(QColor::HexRgb);
    const QString faint = opaque(p.faint).name(QColor::HexRgb);
    const QString accent = opaque(p.accent).name(QColor::HexRgb);
    const QString accentHover = opaque(p.accent).lighter(112).name(QColor::HexRgb);
    const QString accentBg = opaque(p.accentBg).name(QColor::HexRgb);

    const QString qss = QStringLiteral(
        "QDialog { background-color: %1; }"
        "QLabel { color: %2; background: transparent; }"
        "QLabel#dialogSubtitle, QLabel#patternHint, QLabel#previewHeader { color: %3; }"
        "QLineEdit, QSpinBox { background-color: %4; color: %2; border: 1px solid %5; border-radius: 7px;"
        " padding: 7px 10px; selection-background-color: %6; selection-color: #ffffff; }"
        "QLineEdit:focus, QSpinBox:focus { border: 1px solid %6; }"
        "QLineEdit:disabled, QSpinBox:disabled { color: %7; }"
        "QPushButton { background-color: %8; color: %2; border: 1px solid %5; border-radius: 7px;"
        " padding: 8px 18px; min-width: 88px; }"
        "QPushButton:hover { background-color: %9; }"
        "QPushButton:pressed { background-color: %10; }"
        "QPushButton:disabled { color: %7; background-color: %11; border-color: %5; }"
        "QPushButton#renameButton { background-color: %6; color: #ffffff; border: 1px solid %6; }"
        "QPushButton#renameButton:hover { background-color: %12; border-color: %12; }"
        "QPushButton#renameButton:disabled { background-color: %13; color: %3; border-color: %5; }"
        "QScrollArea { background-color: %4; border: 1px solid %5; border-radius: 8px; }"
        "QScrollArea > QWidget > QWidget { background: transparent; }"
        "QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }"
        "QScrollBar::handle:vertical { background: %5; border-radius: 4px; min-height: 24px; }"
        "QScrollBar::handle:vertical:hover { background: %7; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }")
        .arg(bg, text, dim, list, line, accent, faint, card, cardHover, active, pill, accentHover, accentBg);
    setStyleSheet(qss);
    m_applyingStyle = false;
}

void BatchRenameDialog::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange)
        applyStyle();
}

void BatchRenameDialog::setPattern(const QString &pattern)
{
    if (m_pattern->text() == pattern)
        return;
    m_pattern->setText(pattern); // dispara textChanged -> updatePlan
}

void BatchRenameDialog::setStartIndex(int index)
{
    m_start->setValue(index);
}

void BatchRenameDialog::updatePlan()
{
    if (!m_pattern || !m_start)
        return;
    m_plan = BatchRenamer::plan(m_paths, m_pattern->text(), m_start->value());
    if (m_preview)
        m_preview->setPlan(m_plan);

    const bool canApply = m_plan.isValid() && m_plan.hasChanges();
    m_renameButton->setEnabled(canApply);
    m_renameButton->setToolTip(canApply ? QString() : QStringLiteral("Revisá el patrón y los errores antes de renombrar."));

    const Palette &p = pal();
    const QString dimColor = opaque(p.dim).name(QColor::HexRgb);
    const QString dangerColor = opaque(p.danger).name(QColor::HexRgb);
    const QString okColor = opaque(p.text2).name(QColor::HexRgb);

    if (m_plan.isValid()) {
        if (m_plan.hasChanges()) {
            int changes = 0;
            for (const BatchRenameItem &it : m_plan.items) {
                if (!it.unchanged)
                    ++changes;
            }
            m_errorLabel->setText(changes == 1 ? QStringLiteral("Se renombrará 1 archivo.")
                                               : QStringLiteral("Se renombrarán %1 archivos.").arg(changes));
            m_errorLabel->setStyleSheet(QStringLiteral("color: %1;").arg(okColor));
        } else {
            m_errorLabel->setText(QStringLiteral("No hay cambios para aplicar."));
            m_errorLabel->setStyleSheet(QStringLiteral("color: %1;").arg(dimColor));
        }
        return;
    }

    const int maxLines = 4;
    QStringList shown = m_plan.errors.mid(0, maxLines);
    QString text = shown.join(QLatin1Char('\n'));
    if (m_plan.errors.size() > maxLines)
        text += QStringLiteral("\n… y %1 error(es) más.").arg(m_plan.errors.size() - maxLines);
    m_errorLabel->setText(text);
    m_errorLabel->setStyleSheet(QStringLiteral("color: %1;").arg(dangerColor));
}

void BatchRenameDialog::doRename()
{
    if (!m_plan.isValid() || !m_plan.hasChanges())
        return;

    const BatchResult res = BatchRenamer::apply(m_plan);
    if (!res.ok) {
        QString msg = res.error;
        if (res.rolledBack && !res.error.contains(QLatin1String("restaur")))
            msg += QStringLiteral("\nSe restauraron los nombres originales de los archivos ya renombrados.");
        if (!res.rollbackErrors.isEmpty())
            msg += QLatin1Char('\n') + res.rollbackErrors.join(QLatin1Char('\n'));
        // Refrescar la vista previa con el estado real del disco y luego mostrar el error.
        updatePlan();
        m_errorLabel->setText(msg);
        m_errorLabel->setStyleSheet(
            QStringLiteral("color: %1;").arg(opaque(pal().danger).name(QColor::HexRgb)));
        return;
    }

    m_resultPaths = res.newPaths;
    Q_EMIT renamed(m_resultPaths);
    accept();
}
