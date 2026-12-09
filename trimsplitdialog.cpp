#include "trimsplitdialog.h"

#include "dialogplumbing.h"
#include "medialistmodel.h"
#include "tracklistdialog.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QCheckBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <utility>

namespace {
// A time as "m:ss" or "h:mm:ss" (minutes and seconds may run past 60 —
// they fold into the total). False when it is not a time at all.
bool parseTimeText(const QString &text, qint64 &ms)
{
    const QStringList parts = text.trimmed().split(QLatin1Char(':'), Qt::SkipEmptyParts);
    if (parts.size() < 2 || parts.size() > 3)
        return false;
    int totalSeconds = 0;
    for (const QString &part : parts) {
        bool ok = false;
        const int value = part.toInt(&ok);
        if (!ok || value < 0)
            return false;
        totalSeconds = (totalSeconds * 60) + value;
    }
    ms = static_cast<qint64>(totalSeconds) * 1000;
    return true;
}

// The split table's title cell for an unedited row: the k/N default.
QString defaultSuffix(qsizetype index, qsizetype count)
{
    return QStringLiteral("%1/%2").arg(index + 1).arg(count);
}
}

TrimSplitDialog::TrimSplitDialog(const QString &title, qint64 durationMs,
                                 qint64 startMs, qint64 endMs, QWidget *parent)
    : QDialog(parent)
    , m_durationMs(durationMs)
    , m_rangeStart(startMs)
{
    // The split's range: the current window (an unknown end runs to the
    // source's end when that is known).
    m_rangeEnd = endMs > 0 ? endMs : qMax<qint64>(0, durationMs);
    setObjectName("trimSplit");
    setWindowTitle("Split / Trim");
    resize(480, 340);

    QVBoxLayout* layout = new QVBoxLayout(this);
    // The header: the track's title and its total length.
    QString header = title;
    if (m_durationMs > 0)
        header += QStringLiteral(" — %1")
                      .arg(MediaListModel::formatDuration(m_durationMs, true));
    layout->addWidget(new QLabel(header, this));

    // The two modes, one row of exclusive toggles.
    QHBoxLayout* modeRow = new QHBoxLayout;
    layout->addLayout(modeRow);
    m_trimModeButton = new QToolButton(this);
    m_trimModeButton->setObjectName("trimModeButton");
    m_trimModeButton->setText("Trim");
    m_trimModeButton->setCheckable(true);
    m_splitModeButton = new QToolButton(this);
    m_splitModeButton->setObjectName("splitModeButton");
    m_splitModeButton->setText("Split into multiple");
    m_splitModeButton->setCheckable(true);
    if (m_rangeEnd <= 0) {
        // No known length: there is no range to partition.
        m_splitModeButton->setEnabled(false);
        m_splitModeButton->setToolTip(
            "The source's length is unknown — only a start offset can be set");
    }
    QButtonGroup* group = new QButtonGroup(this);
    group->setExclusive(true);
    group->addButton(m_trimModeButton);
    group->addButton(m_splitModeButton);
    modeRow->addWidget(m_trimModeButton);
    modeRow->addWidget(m_splitModeButton);
    modeRow->addStretch();

    m_stack = new QStackedWidget(this);
    m_stack->setObjectName("modeStack");
    layout->addWidget(m_stack, 1);
    buildTrimPage();
    buildSplitPage();
    connect(group, &QButtonGroup::buttonToggled, this,
            [this](QAbstractButton *button, bool) {
                Q_UNUSED(button);
                onModeChanged();
            });

    m_errorLabel = new QLabel(this);
    m_errorLabel->setObjectName("errorLabel");
    m_errorLabel->hide();
    layout->addWidget(m_errorLabel);

    QHBoxLayout* buttons = new QHBoxLayout;
    layout->addLayout(buttons);
    dialog::dialogButtons(this, buttons, "Cancel", "cancelButton", "OK",
                          "okButton", &TrimSplitDialog::onOkClicked);

    // The initial mode: trim (the stack already shows it).
    m_trimModeButton->setChecked(true);

    m_state =
        dialog::dialogUiState(this, QStringLiteral("dialogs.trim_split"));
}

void TrimSplitDialog::buildTrimPage()
{
    QWidget* page = new QWidget(this);
    page->setObjectName("trimPage");
    QVBoxLayout* layout = new QVBoxLayout(page);
    QFormLayout* form = new QFormLayout;
    layout->addLayout(form);

    // "Start at" and "skip the first X seconds" are one field, two
    // readings — the label shows both.
    m_startEdit = new QLineEdit(page);
    m_startEdit->setObjectName("startEdit");
    m_startEdit->setText(MediaListModel::formatDuration(m_rangeStart, true));
    form->addRow("Start at (skip first):", m_startEdit);

    m_endEdit = new QLineEdit(page);
    m_endEdit->setObjectName("endEdit");
    if (m_durationMs > 0) {
        // The current window's end (the whole source's for a fresh row).
        m_endEdit->setText(MediaListModel::formatDuration(m_rangeEnd, true));
    } else {
        m_endEdit->setEnabled(false);
        m_endEdit->setToolTip(
            "The source's length is unknown — it plays to the end");
    }
    form->addRow("End at:", m_endEdit);

    QHBoxLayout* trimLast = new QHBoxLayout;
    m_trimLastCheck = new QCheckBox("Trim last:", page);
    m_trimLastCheck->setObjectName("trimLastCheck");
    m_trimLastEdit = new QLineEdit(page);
    m_trimLastEdit->setObjectName("trimLastEdit");
    m_trimLastEdit->setEnabled(false);  // the checkbox arms it
    if (m_durationMs <= 0) {
        m_trimLastCheck->setEnabled(false);
        m_trimLastCheck->setToolTip(
            "The source's length is unknown — only a start offset can be set");
    }
    trimLast->addWidget(m_trimLastCheck);
    trimLast->addWidget(m_trimLastEdit, 1);
    form->addRow(QString(), trimLast);

    m_summaryLabel = new QLabel(page);
    m_summaryLabel->setObjectName("summaryLabel");
    layout->addWidget(m_summaryLabel);
    layout->addStretch();

    connect(m_startEdit, &QLineEdit::textChanged, this,
            [this](const QString &) { onTrimFieldsChanged(); });
    connect(m_endEdit, &QLineEdit::textChanged, this,
            [this](const QString &) { onTrimFieldsChanged(); });
    connect(m_trimLastCheck, &QCheckBox::toggled, this,
            &TrimSplitDialog::onTrimLastToggled);
    connect(m_trimLastEdit, &QLineEdit::textChanged, this,
            [this](const QString &) { onTrimFieldsChanged(); });

    m_stack->addWidget(page);
    onTrimFieldsChanged();  // the initial summary
}

void TrimSplitDialog::buildSplitPage()
{
    QWidget* page = new QWidget(this);
    page->setObjectName("splitPage");
    QVBoxLayout* layout = new QVBoxLayout(page);

    m_table = new QTableWidget(0, 3, page);
    m_table->setObjectName("segmentsTable");
    m_table->setHorizontalHeaderLabels({ "Start", "End", "Title" });
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(m_table, 1);

    QHBoxLayout* buttons = new QHBoxLayout;
    layout->addLayout(buttons);
    m_addButton = new QPushButton("+ Add segment after", page);
    m_addButton->setObjectName("addSegmentButton");
    m_removeButton = new QPushButton(QStringLiteral("\u2212 Remove segment"), page);
    m_removeButton->setObjectName("removeSegmentButton");
    m_evenSpin = new QSpinBox(page);
    m_evenSpin->setObjectName("evenCountSpin");
    m_evenSpin->setRange(2, 99);
    m_evenSpin->setValue(4);
    m_evenButton = new QPushButton("Split evenly…", page);
    m_evenButton->setObjectName("evenButton");
    m_tracklistButton = new QPushButton(QStringLiteral("From tracklist…"), page);
    m_tracklistButton->setObjectName("tracklistButton");
    buttons->addWidget(m_tracklistButton);
    buttons->addWidget(m_addButton);
    buttons->addWidget(m_removeButton);
    buttons->addStretch();
    buttons->addWidget(m_evenSpin);
    buttons->addWidget(m_evenButton);

    // The single whole-range row (the k/N suffixes update as rows land).
    m_rows.append({ m_rangeStart, m_rangeEnd, QString(), false });
    refreshSplitTable();
    updateSplitButtons();

    connect(m_table, &QTableWidget::cellChanged, this,
            &TrimSplitDialog::onSplitCellChanged);
    connect(m_table->selectionModel(),
            &QItemSelectionModel::selectionChanged, this,
            [this](const QItemSelection &, const QItemSelection &) {
                updateSplitButtons();
            });
    connect(m_addButton, &QPushButton::clicked, this,
            &TrimSplitDialog::onAddSegmentClicked);
    connect(m_removeButton, &QPushButton::clicked, this,
            &TrimSplitDialog::onRemoveSegmentClicked);
    connect(m_evenButton, &QPushButton::clicked, this,
            &TrimSplitDialog::onSplitEvenlyClicked);
    connect(m_tracklistButton, &QPushButton::clicked, this,
            &TrimSplitDialog::onTracklistClicked);

    m_stack->addWidget(page);
}

QList<TrimSplitDialog::Segment> TrimSplitDialog::segments() const
{
    QString problem;
    return computeSegments(&problem);
}

QList<TrimSplitDialog::Segment> TrimSplitDialog::computeSegments(
    QString *problem) const
{
    if (m_trimModeButton->isChecked())
        return trimResult(problem);
    return splitResult(problem);
}

QList<TrimSplitDialog::Segment> TrimSplitDialog::trimResult(
    QString *problem) const
{
    // The trim: one segment, the title kept (an empty suffix).
    auto fail = [problem](const QString &message) {
        if (problem != nullptr)
            *problem = message;
    };
    qint64 start = 0;
    const QString startText = m_startEdit->text().trimmed();
    if (!startText.isEmpty() && !parseTimeText(startText, start)) {
        fail(QStringLiteral("Start at: enter a time as m:ss or h:mm:ss."));
        return {};
    }
    qint64 end = 0;
    if (m_trimLastCheck->isChecked()) {
        // "Trim last X" computes the end from the source's length.
        qint64 last = 0;
        const QString lastText = m_trimLastEdit->text().trimmed();
        if (!lastText.isEmpty() && !parseTimeText(lastText, last)) {
            fail(QStringLiteral("Trim last: enter a time as m:ss or h:mm:ss."));
            return {};
        }
        end = m_durationMs - qMin(last, m_durationMs);
    } else {
        const QString endText = m_endEdit->text().trimmed();
        if (!endText.isEmpty()) {
            if (!parseTimeText(endText, end)) {
                fail(QStringLiteral("End at: enter a time as m:ss or h:mm:ss."));
                return {};
            }
            if (m_durationMs > 0)
                end = qMin(end, m_durationMs);
        } else if (m_durationMs > 0) {
            // An empty "End at" runs to the source's end.
            end = m_durationMs;
        }
    }
    if (end > 0 && start >= end) {
        fail(QStringLiteral("The start must be before the end."));
        return {};
    }
    if (m_durationMs > 0 && start >= m_durationMs) {
        fail(QStringLiteral("The start must be within the source's length."));
        return {};
    }
    return { Segment{ start, end, QString() } };
}

QList<TrimSplitDialog::Segment> TrimSplitDialog::splitResult(
    QString *problem) const
{
    // The split: every cell parsed, the partition re-checked against the
    // range (the edits clamp, but a cell may hold unapplied text).
    auto fail = [problem](const QString &message) {
        if (problem != nullptr)
            *problem = message;
    };
    if (m_rows.size() < 2) {
        fail(QStringLiteral("A split needs at least two segments."));
        return {};
    }
    QList<Segment> out;
    out.reserve(m_rows.size());
    qint64 prevEnd = m_rangeStart;
    for (int i = 0; i < m_rows.size(); ++i) {
        const SplitRowData &row = m_rows.at(i);
        const QString startText = m_table->item(i, 0)->text().trimmed();
        const QString endText = m_table->item(i, 1)->text().trimmed();
        qint64 start = row.startMs;
        qint64 end = row.endMs;
        if (!parseTimeText(startText, start) || !parseTimeText(endText, end)) {
            fail(QStringLiteral("Enter every time as m:ss or h:mm:ss."));
            return {};
        }
        if ((i == 0 && start != m_rangeStart) || (i > 0 && start != prevEnd)) {
            fail(QStringLiteral(
                "The segments must be consecutive, from the range's start."));
            return {};
        }
        if (start >= end) {
            fail(QStringLiteral("Each segment needs a start before its end."));
            return {};
        }
        if (i == m_rows.size() - 1 && end != m_rangeEnd) {
            fail(QStringLiteral("The last segment must end at the range's end."));
            return {};
        }
        out.append(Segment{ start, end,
                            row.suffixEdited ? row.suffix
                                             : defaultSuffix(i, m_rows.size()), });
        prevEnd = end;
    }
    return out;
}

void TrimSplitDialog::onOkClicked()
{
    QString problem;
    const QList<Segment> segments = computeSegments(&problem);
    if (segments.isEmpty()) {
        showError(problem);
        return;
    }
    accept();
}

void TrimSplitDialog::onModeChanged()
{
    m_errorLabel->hide();
    m_stack->setCurrentWidget(
        m_trimModeButton->isChecked() ? m_stack->widget(0) : m_stack->widget(1));
}

void TrimSplitDialog::onTrimFieldsChanged()
{
    if (m_updating)
        return;
    // "Trim last" on: the end follows duration − trimLast.
    if (m_trimLastCheck->isChecked()) {
        qint64 last = 0;
        parseTimeText(m_trimLastEdit->text(), last);
        const qint64 end = m_durationMs - qMin(last, m_durationMs);
        m_updating = true;
        m_endEdit->setText(MediaListModel::formatDuration(end, true));
        m_updating = false;
    }
    // The live summary: the resulting length (an unknown source with no
    // end reads as "to the end").
    qint64 start = 0;
    parseTimeText(m_startEdit->text(), start);
    qint64 end = 0;
    if (m_trimLastCheck->isChecked()) {
        qint64 last = 0;
        parseTimeText(m_trimLastEdit->text(), last);
        end = m_durationMs - qMin(last, m_durationMs);
    } else {
        const QString endText = m_endEdit->text().trimmed();
        if (!endText.isEmpty() && parseTimeText(endText, end)) {
            if (m_durationMs > 0)
                end = qMin(end, m_durationMs);
        } else if (endText.isEmpty() && m_durationMs > 0) {
            end = m_durationMs;
        }
    }
    const qint64 length = end > start ? end - start : 0;
    m_summaryLabel->setText(end == 0 && m_durationMs == 0
        ? QStringLiteral("Resulting length: to the end of the source")
        : QStringLiteral("Resulting length: %1")
              .arg(MediaListModel::formatDuration(length, true)));
}

void TrimSplitDialog::onTrimLastToggled(bool checked)
{
    m_trimLastEdit->setEnabled(checked);
    if (checked) {
        m_endEdit->setReadOnly(true);
    } else {
        m_endEdit->setReadOnly(false);
        m_updating = true;
        m_endEdit->setText(m_durationMs > 0
            ? MediaListModel::formatDuration(m_rangeEnd, true) : QString());
        m_updating = false;
    }
    onTrimFieldsChanged();
}

void TrimSplitDialog::onSplitCellChanged(int row, int column)
{
    if (m_updating || row < 0 || row >= m_rows.size())
        return;
    if (column == 2) {
        // The title suffix: the user's text wins (the k/N default is gone).
        m_rows[row].suffixEdited = true;
        m_rows[row].suffix = m_table->item(row, column)->text().trimmed();
        return;
    }
    qint64 value = 0;
    if (!parseTimeText(m_table->item(row, column)->text(), value)) {
        refreshSplitTable();  // the text is not a time: revert to the model
        return;
    }
    if (column == 0) {
        if (row == 0) {
            refreshSplitTable();  // the range's start is fixed
            return;
        }
        // Moving this row's start moves the shared boundary: the previous
        // row's end follows.
        const qint64 lo = m_rows[row - 1].startMs + 1;
        const qint64 hi = m_rows[row].endMs - 1;
        if (value < lo || value > hi) {
            refreshSplitTable();
            return;
        }
        m_rows[row - 1].endMs = value;
        m_rows[row].startMs = value;
    } else {
        const int last = static_cast<int>(m_rows.size()) - 1;
        if (row == last) {
            refreshSplitTable();  // the range's end is fixed
            return;
        }
        // Moving this row's end moves the shared boundary: the next row's
        // start follows.
        const qint64 lo = m_rows[row].startMs + 1;
        const qint64 hi = m_rows[row + 1].endMs - 1;
        if (value < lo || value > hi) {
            refreshSplitTable();
            return;
        }
        m_rows[row].endMs = value;
        m_rows[row + 1].startMs = value;
    }
    refreshSplitTable();
}

void TrimSplitDialog::onAddSegmentClicked()
{
    const int row = selectedSplitRow();
    if (row < 0) {
        showError("Select a segment to split it.");
        return;
    }
    const qint64 span = m_rows[row].endMs - m_rows[row].startMs;
    if (span < 2) {
        showError("The selected segment is too short to split.");
        return;
    }
    // The new row starts where the previous one ends: the selected row's
    // span is halved, the second half becomes the new row.
    const qint64 mid = m_rows[row].startMs + (span / 2);
    SplitRowData second = m_rows[row];
    second.startMs = mid;
    m_rows[row].endMs = mid;
    m_rows.insert(row + 1, second);
    refreshSplitTable();
    m_table->selectRow(row + 1);
}

void TrimSplitDialog::onRemoveSegmentClicked()
{
    const int row = selectedSplitRow();
    if (row < 0) {
        showError("Select a segment to remove it.");
        return;
    }
    // The removed row's span merges into the previous one (its end
    // extends); the last row is simply dropped.
    const SplitRowData removed = m_rows.takeAt(row);
    if (row > 0) {
        m_rows[row - 1].endMs = removed.endMs;
    }
    refreshSplitTable();
}

void TrimSplitDialog::onSplitEvenlyClicked()
{
    const int count = m_evenSpin->value();
    const qint64 span = m_rangeEnd - m_rangeStart;
    if (span < count) {
        showError("The range is too short for that many segments.");
        return;
    }
    // Equal segments over the range (the remainder's ms go to the first).
    const qint64 base = span / count;
    const qint64 remainder = span % count;
    m_rows.clear();
    qint64 position = m_rangeStart;
    for (int i = 0; i < count; ++i) {
        const qint64 length = base + (i < remainder ? 1 : 0);
        m_rows.append({ position, position + length, QString(), false });
        position += length;
    }
    refreshSplitTable();
}

void TrimSplitDialog::onTracklistClicked()
{
    TracklistDialog* dialog = new TracklistDialog(this);
    connect(dialog, &QDialog::finished, this, [this, dialog](int result) {
        if (result == QDialog::Accepted)
            applyTracklist(dialog->entries());
        dialog->deleteLater();
    });
    // Modal to the split dialog, non-blocking: the table stays testable
    // (the result lands in the finished slot above).
    dialog->setModal(true);
    dialog->open();
}

void TrimSplitDialog::applyTracklist(
    const QList<TracklistDialog::Entry> &entries)
{
    // The entries inside the range (the parser sorts and dedupes):
    // times before the range's start are skipped, times at or past its
    // end are outside the split.
    QList<TracklistDialog::Entry> kept;
    for (const TracklistDialog::Entry &entry : entries) {
        if (entry.startMs >= m_rangeStart && entry.startMs < m_rangeEnd)
            kept.append(entry);
    }
    // A tracklist that starts after the range's start keeps the head as
    // an extra (untitled) segment — the partition stays gapless.
    const bool prepend =
        !kept.isEmpty() && kept.first().startMs > m_rangeStart;
    if (!prepend && kept.size() < 2) {
        showError(kept.isEmpty()
                      ? QStringLiteral(
                            "The tracklist holds no timestamps inside the "
                            "range.")
                      : QStringLiteral(
                            "The tracklist holds a single timestamp inside "
                            "the range — nothing to split."));
        return;
    }
    m_errorLabel->hide();
    QList<SplitRowData> rows;
    if (prepend)
        rows.append({ m_rangeStart, kept.first().startMs, QString(), false });
    for (int i = 0; i < kept.size(); ++i) {
        const qint64 start = kept.at(i).startMs;
        const qint64 end = i + 1 < kept.size()
                               ? kept.at(i + 1).startMs
                               : m_rangeEnd;
        const QString &title = kept.at(i).title;
        rows.append({ start, end, title, !title.isEmpty() });
    }
    m_rows = std::move(rows);
    refreshSplitTable();
}

void TrimSplitDialog::updateSplitButtons()
{
    const int selected = selectedSplitRow();
    m_addButton->setEnabled(selected >= 0);
    m_removeButton->setEnabled(selected >= 0 && m_rows.size() > 2);
}

void TrimSplitDialog::refreshSplitTable()
{
    m_updating = true;
    m_table->setRowCount(static_cast<int>(m_rows.size()));
    for (int i = 0; i < m_rows.size(); ++i) {
        const SplitRowData &row = m_rows.at(i);
        // The range's ends are fixed: the first start and the last end
        // are not editable.
        const bool startFixed = i == 0;
        const bool endFixed = i == m_rows.size() - 1;
        QTableWidgetItem* startItem =
            new QTableWidgetItem(MediaListModel::formatDuration(row.startMs, true));
        if (startFixed)
            startItem->setFlags(startItem->flags() & ~Qt::ItemIsEditable);
        QTableWidgetItem* endItem =
            new QTableWidgetItem(MediaListModel::formatDuration(row.endMs, true));
        if (endFixed)
            endItem->setFlags(endItem->flags() & ~Qt::ItemIsEditable);
        const QString title = row.suffixEdited ? row.suffix : defaultSuffix(i, m_rows.size());
        m_table->setItem(i, 0, startItem);
        m_table->setItem(i, 1, endItem);
        m_table->setItem(i, 2, new QTableWidgetItem(title));
    }
    m_updating = false;
}

int TrimSplitDialog::selectedSplitRow() const
{
    const QList<QTableWidgetItem*> selected = m_table->selectedItems();
    if (selected.size() != 3)  // a whole row: its three cells
        return -1;
    int row = -1;
    for (QTableWidgetItem* item : selected) {
        if (row < 0)
            row = item->row();
        else if (item->row() != row)
            return -1;
    }
    return row;
}

void TrimSplitDialog::showError(const QString &message)
{
    m_errorLabel->setText(message);
    m_errorLabel->show();
}

#include "trimsplitdialog.moc"
